#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Add genuine editable PresentationML entrance effects to the five bundled decks.
Run on the packaging/staging copy, never on a user's documents.
"""
import argparse
import json
import os
from pathlib import Path
import re
import tempfile
import xml.etree.ElementTree as ET
from xml.parsers import expat
from zipfile import ZipFile

P = "http://schemas.openxmlformats.org/presentationml/2006/main"
A = "http://schemas.openxmlformats.org/drawingml/2006/main"
NS = {"p": P, "a": A}
Q = lambda n: "{" + P + "}" + n
SLIDE = re.compile(r"ppt/slides/slide[0-9]+\.xml$")
VERSION = "2026.5"

def text_targets(root):
    # Only independent text shapes. Leave title and decorative/background
    # elements visible, and do not change existing text or geometry.
    shapes = []
    for shape in root.findall("p:cSld/p:spTree/p:sp", NS):
        prop = shape.find("p:nvSpPr/p:cNvPr", NS)
        if prop is None or prop.get("hidden") in ("1", "true"):
            continue
        txt = "".join(x.text or "" for x in shape.findall(".//a:t", NS)).strip()
        sid = prop.get("id", "")
        if txt and sid.isdigit() and int(sid)>0:
            shapes.append(int(sid))
    if len(set(shapes)) != len(shapes):
        raise ValueError("duplicate text shape IDs")
    return shapes[1:5] if len(shapes)>1 else []

def timing(ids):
    # Same native timing structure as PptTransition.cpp: one click per
    # slide, subsequent text blocks fade in a short sequential cascade.
    # Keep all node IDs distinct and use real spTgt references.
    children = []
    nid = 4
    for i, sid in enumerate(ids):
        g,e,v,f = range(nid,nid+4)
        nid += 4
        target = f'<p:tgtEl><p:spTgt spid="{sid}"/></p:tgtEl>'
        behavior = (
            f'<p:set><p:cBhvr><p:cTn id="{v}" dur="1" fill="hold">'
            '<p:stCondLst><p:cond delay="0"/></p:stCondLst></p:cTn>'
            f'{target}<p:attrNameLst><p:attrName>style.visibility</p:attrName>'
            '</p:attrNameLst></p:cBhvr><p:to><p:strVal val="visible"/></p:to></p:set>'
            f'<p:animEffect transition="in" filter="fade"><p:cBhvr>'
            f'<p:cTn id="{f}" dur="400"/>{target}</p:cBhvr></p:animEffect>'
        )
        kind = "clickEffect" if i == 0 else "afterEffect"
        children.append(
            f'<p:par><p:cTn id="{g}" fill="hold"><p:stCondLst>'
            f'<p:cond delay="{400*i}"/></p:stCondLst><p:childTnLst>'
            f'<p:par><p:cTn id="{e}" presetID="10" presetClass="entr" '
            f'presetSubtype="0" fill="hold" nodeType="{kind}">'
            '<p:stCondLst><p:cond delay="0"/></p:stCondLst>'
            f'<p:childTnLst>{behavior}</p:childTnLst></p:cTn></p:par>'
            '</p:childTnLst></p:cTn></p:par>'
        )
    return (
        f'<p:timing xmlns:p="{P}"><p:tnLst><p:par>'
        '<p:cTn id="1" dur="indefinite" restart="never" nodeType="tmRoot"><p:childTnLst>'
        '<p:seq concurrent="1" nextAc="seek"><p:cTn id="2" dur="indefinite" '
        'nodeType="mainSeq"><p:childTnLst><p:par><p:cTn id="3" fill="hold">'
        '<p:stCondLst><p:cond delay="indefinite"/></p:stCondLst><p:childTnLst>'
        + "".join(children) +
        '</p:childTnLst></p:cTn></p:par></p:childTnLst></p:cTn>'
        '<p:prevCondLst><p:cond evt="onPrev" delay="0"><p:tgtEl><p:sldTgt/>'
        '</p:tgtEl></p:cond></p:prevCondLst><p:nextCondLst><p:cond evt="onNext" delay="0">'
        '<p:tgtEl><p:sldTgt/></p:tgtEl></p:cond></p:nextCondLst>'
        '</p:seq></p:childTnLst></p:cTn></p:par></p:tnLst></p:timing>'
    ).encode("utf-8")

def patch(xml, target_selector=text_targets, transition=False):
    root = ET.fromstring(xml)
    if root.tag != Q("sld"):
        raise ValueError("not a slide")
    if root.find("p:timing", NS) is not None:
        return xml
    ids = target_selector(root)
    if not ids:
        return xml
    # Insert by XML byte position, before direct extLst or root end.
    # Avoid namespace reserialization or rewriting unknown XML content.
    parser = expat.ParserCreate(namespace_separator=" ")
    depth = 0
    insertion = None
    def start(name, attrs):
        nonlocal depth, insertion
        if depth == 1 and name == P + " extLst":
            insertion = parser.CurrentByteIndex
        depth += 1
    def end(name):
        nonlocal depth, insertion
        depth -= 1
        if depth == 0 and insertion is None:
            insertion = parser.CurrentByteIndex
    parser.StartElementHandler = start
    parser.EndElementHandler = end
    parser.Parse(xml, True)
    if insertion is None or xml[insertion:insertion+1] != b"<":
        raise ValueError("no safe insertion position")
    fade = (f'<p:transition xmlns:p="{P}" spd="med" advClick="1"><p:fade/></p:transition>'.encode()
            if transition and root.find("p:transition", NS) is None else b"")
    output = xml[:insertion] + fade + timing(ids) + xml[insertion:]
    newroot = ET.fromstring(output)
    assert ET.tostring(root.find("p:cSld", NS)) == ET.tostring(newroot.find("p:cSld", NS))
    assert animation_count(output) == len(ids)
    return output

def animation_count(xml):
    root = ET.fromstring(xml)
    timing_node = root.find("p:timing", NS)
    if timing_node is None:
        return 0
    shape_ids = {x.get("id") for x in root.findall(".//p:spTree//p:cNvPr", NS)}
    effects = timing_node.findall(".//p:animEffect", NS)
    for effect in effects:
        target = effect.find(".//p:spTgt", NS)
        if target is None or target.get("spid") not in shape_ids:
            raise ValueError("animation target is missing")
    return len(effects)

def process(path, verify, target_selector=text_targets, transition=False):
    with ZipFile(path) as z:
        if z.testzip() is not None:
            raise ValueError(f"corrupt source: {path}")
        slides = [i for i in z.infolist() if SLIDE.fullmatch(i.filename)]
        if not slides:
            raise ValueError(f"no slides: {path}")
        changes = {}
        total = 0
        for i in slides:
            original = z.read(i)
            revised = original if verify else patch(original, target_selector, transition)
            if revised != original:
                changes[i.filename] = revised
            total += animation_count(revised)
        if not total:
            raise ValueError(f"no native animation: {path}")
        if changes:
            fd, tmp = tempfile.mkstemp(suffix=".pptx", dir=path.parent)
            os.close(fd)
            try:
                with ZipFile(tmp, "w") as out:
                    for item in z.infolist():
                        out.writestr(item, changes.get(item.filename, z.read(item)))
                with ZipFile(tmp) as check:
                    if check.testzip() is not None:
                        raise ValueError("corrupt generated presentation")
            except BaseException:
                Path(tmp).unlink(missing_ok=True)
                raise
        else:
            tmp = None
    if tmp:
        os.replace(tmp, path)
    print(f"PASS {path.name}: {total} native entrance effects, {len(changes)} slides updated")

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("templates", type=Path)
    parser.add_argument("--verify", action="store_true")
    args = parser.parse_args()
    library = args.templates / "DUNG_OFFICE_THU_VIEN_BIEU_MAU_2026"
    decks = sorted((library / "06_POWERPOINT").rglob("*.pptx"))
    if len(decks) != 5:
        raise ValueError(f"Expected five bundled presentations, got {len(decks)}")
    for deck in decks:
        process(deck, args.verify)
    manifest = library / "manifest.json"
    meta = json.loads(manifest.read_text(encoding="utf-8-sig"))
    if args.verify:
        if meta["version"] != VERSION:
            raise ValueError("animated template library version mismatch")
    else:
        meta["version"] = VERSION
        manifest.write_text(json.dumps(meta, ensure_ascii=False, indent=2)+"\n", encoding="utf-8")

if __name__ == "__main__":
    main()
