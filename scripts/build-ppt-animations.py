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

    build_design_pack(args.templates, args.verify)

# Offline original templates use the same native animation writer above.
import csv
import json
import io
import xml.etree.ElementTree as ET
from pathlib import Path
from zipfile import ZipFile
from PIL import Image, ImageDraw
from pptx import Presentation
from pptx.dml.color import RGBColor
from pptx.enum.shapes import MSO_SHAPE, MSO_SHAPE_TYPE
from pptx.enum.text import MSO_ANCHOR, PP_ALIGN
from pptx.util import Inches, Pt

DECKS = [
    ("01_Bai_giang.pptx", "BÀI GIẢNG", ("173B35","F3F7F5","137C70","DCEEE7"),
     "Chủ đề bài học", "Khám phá kiến thức • Thực hành • Tổng kết",
     [
       ("Mục tiêu bài học", [("Nhận biết","Nêu được khái niệm và đặc điểm chính."),("Giải thích","Liên hệ nội dung với ví dụ thực tế."),("Vận dụng","Thực hiện một nhiệm vụ ngắn.")]),
       ("Khám phá nội dung", [("Khái niệm","Trình bày nội dung trọng tâm tại đây."),("Ví dụ","Thêm ví dụ gần gũi với người học."),("Liên hệ","Đặt câu hỏi để mở rộng kiến thức.")]),
       ("Thực hành", [("Quan sát","Đọc yêu cầu và xác định vấn đề."),("Thực hiện","Trao đổi hoặc làm bài cá nhân."),("Chia sẻ","Trình bày kết quả và góp ý.")])
     ], "Điều em ghi nhớ", "Viết lại một ý quan trọng nhất sau bài học."),
    ("02_Thuyet_trinh_sinh_vien.pptx", "THUYẾT TRÌNH", ("241B46","F5F4FB","6552BB","E9E4F7"),
     "Đề tài nghiên cứu", "Tên nhóm • Môn học • Học kỳ",
     [
       ("Bối cảnh và câu hỏi", [("Bối cảnh","Giới thiệu vấn đề cần tìm hiểu."),("Câu hỏi","Xác định trọng tâm của đề tài."),("Mục tiêu","Nêu kết quả cần đạt được.")]),
       ("Phương pháp", [("Thu thập","Mô tả nguồn tài liệu hoặc dữ liệu."),("Phân tích","Trình bày cách xử lý thông tin."),("Đánh giá","Nêu tiêu chí và giới hạn.")]),
       ("Kết quả chính", [("Phát hiện 1","Thay bằng kết quả và bằng chứng."),("Phát hiện 2","Bổ sung số liệu hoặc nhận xét."),("Hàm ý","Giải thích ý nghĩa của kết quả.")])
     ], "Thông điệp chính", "Tóm tắt phát hiện quan trọng nhất trong một câu."),
    ("03_Gioi_thieu_du_an.pptx", "GIỚI THIỆU DỰ ÁN", ("4B2C19","FBF6EF","A4502F","F3E1D3"),
     "Ý tưởng của bạn", "Vấn đề • Giải pháp • Kế hoạch",
     [
       ("Vấn đề cần giải quyết", [("Người dùng","Ai đang gặp khó khăn?"),("Nhu cầu","Vấn đề nào cần ưu tiên?"),("Cơ hội","Vì sao giải pháp này cần thiết?")]),
       ("Giải pháp đề xuất", [("Tính năng","Mô tả phần giá trị cốt lõi."),("Trải nghiệm","Giải thích cách sử dụng."),("Khác biệt","Nêu ưu điểm có thể kiểm chứng.")]),
       ("Kế hoạch thực hiện", [("Chuẩn bị","Xác định phạm vi và nguồn lực."),("Thử nghiệm","Kiểm chứng bằng phiên bản mẫu."),("Hoàn thiện","Đánh giá và điều chỉnh.")])
     ], "Bước tiếp theo", "Xác định hành động cụ thể để bắt đầu dự án."),
]
CATALOG = "00_HUONG_DAN_VA_DANH_MUC/DANH_MUC_TAP_TIN.csv"
FOLDER = "ppt-offline-design"
HEADER = ["Duong_dan","Tinh_trang","Nguon_goc","URL","Dinh_dang"]
ASSETS = ("book.png", "research.png", "project.png")

def illustration(path, index, colors):
    # Original transparent illustrations, no downloaded artwork or fonts.
    ink, _, accent, tint = colors
    im = Image.new("RGBA", (512,512))
    d = ImageDraw.Draw(im)
    d.ellipse((42,42,470,470), fill="#"+tint)
    white = "#FFFFFF"
    dark = "#"+ink
    main = "#"+accent
    if index == 0:
        d.rounded_rectangle((103,140,409,365),radius=24,fill=dark)
        for coords in [(119,154,249,349),(263,154,393,349)]:
            d.rounded_rectangle(coords,radius=12,fill=white)
        for y in (193,222,251,280,309):
            d.rounded_rectangle((139,y,229,y+8),radius=4,fill=main)
            d.rounded_rectangle((283,y,373,y+8),radius=4,fill=main)
        d.line((256,153,256,352),fill=dark,width=9)
    elif index == 1:
        d.rounded_rectangle((114,99,364,392),radius=20,fill=white,outline=dark,width=9)
        for x,h in [(145,72),(195,115),(245,156)]:
            d.rounded_rectangle((x,319-h,x+32,319),radius=7,fill=main)
        d.ellipse((270,250,413,393),fill=white,outline=dark,width=16)
        d.line((379,366,443,430),fill=dark,width=22)
    else:
        d.polygon([(256,90),(330,198),(330,328),(182,328),(182,198)],fill=white)
        d.polygon([(256,90),(330,198),(182,198)],fill=main)
        d.ellipse((221,213,291,283),fill=dark)
        d.polygon([(182,253),(124,338),(182,328)],fill=main)
        d.polygon([(330,253),(388,338),(330,328)],fill=main)
        d.polygon([(220,338),(292,338),(256,423)],fill=main)
    im.save(path)

def named_targets(root):
    ids=[]
    for shape in root.findall("p:cSld/p:spTree/*", NS):
        prop=shape.find(".//p:cNvPr",NS)
        if prop is not None and prop.get("name","").startswith("DungReveal"):
            ids.append(int(prop.get("id")))
    if not ids or len(ids)!=len(set(ids)):
        raise ValueError("missing or duplicate named animation targets")
    return ids

def rgb(value):
    return RGBColor.from_string(value)

def box(slide,x,y,w,h,color,rounded=True):
    shape = slide.shapes.add_shape(MSO_SHAPE.ROUNDED_RECTANGLE if rounded else MSO_SHAPE.RECTANGLE,
                                  *map(Inches,(x,y,w,h)))
    shape.fill.solid()
    shape.fill.fore_color.rgb = rgb(color)
    shape.line.fill.background()
    return shape

def text(slide,x,y,w,h,value,pt,color,bold=False):
    shape = slide.shapes.add_textbox(*map(Inches,(x,y,w,h)))
    frame = shape.text_frame
    frame.word_wrap = True
    frame.vertical_anchor = MSO_ANCHOR.MIDDLE
    frame.margin_left = frame.margin_right = frame.margin_top = frame.margin_bottom = 0
    p = frame.paragraphs[0]
    p.alignment = PP_ALIGN.LEFT
    r = p.add_run()
    r.text = value
    r.font.name = "Arial"
    r.font.size = Pt(pt)
    r.font.bold = bold
    r.font.color.rgb = rgb(color)
    return shape

def generate(path, deck, asset):
    _, label, colors, title, subtitle, pages, close, summary = deck
    ink, paper, accent, tint = colors
    prs = Presentation()
    prs.slide_width = Inches(13.333333)
    prs.slide_height = Inches(7.5)
    def page(i,dark):
        slide=prs.slides.add_slide(prs.slide_layouts[6])
        slide.background.fill.solid()
        slide.background.fill.fore_color.rgb=rgb(ink if dark else paper)
        color="FFFFFF" if dark else ink
        text(slide,.75,.34,10,.28,label,11,color,True)
        text(slide,11.8,6.92,.85,.28,f"{i:02d} / 05",11,color)
        box(slide,.75,6.85,10.6,.025,tint if dark else accent,False)
        return slide
    slide=page(1,True)
    box(slide,9.5,1.35,3.08,4.83,accent)
    slide.shapes.add_picture(str(asset),Inches(9.65),Inches(2.18),width=Inches(2.78),height=Inches(2.78)).name="DungIllustration"
    text(slide,.8,1.65,8,2.2,title,51,"FFFFFF",True)
    text(slide,.83,4.1,7.7,1.05,subtitle,22,tint).name="DungRevealSubtitle"
    text(slide,.83,5.7,7.5,.52,"Thay nội dung bằng thông tin của bạn",15,"FFFFFF")
    for i,(heading,cards) in enumerate(pages,2):
        slide=page(i,False)
        text(slide,.75,.91,11.8,.9,heading,36,ink,True)
        for k,(name,body) in enumerate(cards):
            x=.75+4.03*k
            box(slide,x,2.16,3.78,4,"FFFFFF")
            box(slide,x+.26,2.46,.72,.55,tint)
            text(slide,x+.39,2.52,.53,.42,f"{k+1:02d}",15,accent,True)
            text(slide,x+.26,3.27,3.28,.76,name,25,ink,True)
            text(slide,x+.26,4.23,3.24,1.5,body,19,ink).name=f"DungRevealCard{k+1}"
    slide=page(5,True)
    text(slide,.75,1.17,11.7,1.15,close,39,"FFFFFF",True)
    box(slide,.75,2.73,11.82,2.55,accent)
    text(slide,1.17,3.06,10.95,1.8,summary,33,"FFFFFF",True).name="DungRevealSummary"
    text(slide,.77,5.77,11.5,.52,"Cảm ơn bạn đã theo dõi",20,tint)
    prs.save(path)

def preview(path, prs):
    """Layout miniature from the actual cover shapes; no rendering or network at app startup."""
    width, height = 320, 180
    slide=prs.slides[0]
    image=Image.new("RGB",(width,height),"#"+str(slide.background.fill.fore_color.rgb))
    draw=ImageDraw.Draw(image)
    for shape in slide.shapes:
        x=round(shape.left*width/prs.slide_width)
        y=round(shape.top*height/prs.slide_height)
        w=max(1,round(shape.width*width/prs.slide_width))
        h=max(1,round(shape.height*height/prs.slide_height))
        if shape.shape_type==MSO_SHAPE_TYPE.PICTURE:
            icon=Image.open(io.BytesIO(shape.image.blob)).convert("RGBA").resize((w,h),Image.Resampling.LANCZOS)
            image.paste(icon,(x,y),icon)
        elif shape.has_text_frame and shape.text.strip():
            # Miniatures intentionally represent text with strokes; preserve the
            # actual color, location and hierarchy instead of shrinking glyphs.
            runs=[run for paragraph in shape.text_frame.paragraphs for run in paragraph.runs]
            if not runs:
                continue
            color="#"+str(runs[0].font.color.rgb)
            size=runs[0].font.size.pt if runs[0].font.size else 12
            stroke=max(2,round(size/11))
            length=min(w,max(12,round(len(shape.text)*size/16)))
            draw.rounded_rectangle((x,y+h//2,x+length,y+h//2+stroke),radius=1,fill=color)
        else:
            draw.rounded_rectangle((x,y,x+w,y+h),radius=min(5,w//3,h//3),fill="#"+str(shape.fill.fore_color.rgb))
    image.save(path)

def verify(root):
    meta=json.loads((root/"manifest.json").read_text(encoding="utf-8"))
    if meta["id"]!=FOLDER or meta["version"]!="2026.3":
        raise ValueError("wrong design pack identity")
    with (root/CATALOG).open(encoding="utf-8-sig",newline="") as f:
        rows=list(csv.reader(f))
    expected=["01_PowerPoint/"+d[0] for d in DECKS]
    if rows[0]!=HEADER or [r[0] for r in rows[1:]]!=expected:
        raise ValueError("invalid design catalog")
    for asset in ASSETS:
        with Image.open(root/"assets"/asset) as img:
            if img.mode!="RGBA" or img.size!=(512,512) or img.getpixel((0,0))[3]!=0:
                raise ValueError("invalid transparent asset")
        with Image.open(root/"assets"/asset) as img:
            img.verify()
    for rel in expected:
        path=root/rel
        with ZipFile(path) as z:
            if z.testzip() is not None:
                raise ValueError(f"bad zip {path}")
            slides=[z.read(n) for n in z.namelist() if SLIDE.fullmatch(n)]
            for xml in slides:
                slide_root=ET.fromstring(xml)
                if animation_count(xml)!=len(named_targets(slide_root)) or slide_root.find("p:transition/p:fade",NS) is None:
                    raise ValueError(f"missing animation or transition: {path}")
            if len(slides)!=5 or not any(n.startswith("ppt/media/") for n in z.namelist()):
                raise ValueError(f"missing embedded illustration: {path}")
        prs=Presentation(path)
        if len(prs.slides)!=5 or any(sum(bool(s.has_text_frame and s.text.strip()) for s in slide.shapes)<3 for slide in prs.slides):
            raise ValueError(f"not five editable slides: {path}")
        for slide in prs.slides:
            for shape in slide.shapes:
                if shape.left<0 or shape.top<0 or shape.left+shape.width>prs.slide_width or shape.top+shape.height>prs.slide_height:
                    raise ValueError(f"out-of-slide shape: {path}")
        with Image.open(path.with_suffix(".png")) as img:
            img.verify()
        with Image.open(path.with_suffix(".png")) as img:
            if img.size!=(320,180):
                raise ValueError(f"invalid design preview: {path}")
        print("PASS",rel,"5 editable slides and preview")


def build_design_pack(templates, verify_only):
    root=templates/FOLDER
    if not verify_only:
        (root/"01_PowerPoint").mkdir(parents=True,exist_ok=True)
        (root/"assets").mkdir(parents=True,exist_ok=True)
        (root/CATALOG).parent.mkdir(parents=True,exist_ok=True)
        (root/"manifest.json").write_text(json.dumps({"id":FOLDER,"name":"PowerPoint thiết kế offline","version":"2026.3"},ensure_ascii=False,indent=2)+"\n",encoding="utf-8")
        with (root/CATALOG).open("w",encoding="utf-8-sig",newline="") as f:
            writer=csv.writer(f)
            writer.writerow(HEADER)
            for index,deck in enumerate(DECKS):
                rel="01_PowerPoint/"+deck[0]
                asset=root/"assets"/ASSETS[index]
                illustration(asset,index,deck[2])
                generate(root/rel,deck,asset)
                process(root/rel,False,named_targets,True)
                preview((root/rel).with_suffix(".png"),Presentation(root/rel))
                writer.writerow([rel,"Mẫu tự thiết kế","Dũng Office - 5 slide chỉnh sửa được","","PPTX"])
    verify(root)

if __name__=="__main__":
    main()

if __name__ == "__main__":
    main()
