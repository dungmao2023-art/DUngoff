"""Two slides with one uniquely colored, identically named moving object.
No external assets, no entrance animations, no timing ambiguity."""
import sys
from pathlib import Path
from zipfile import ZipFile
from tempfile import TemporaryDirectory
from lxml import etree as ET
from pptx import Presentation
from pptx.util import Inches
from pptx.enum.shapes import MSO_SHAPE
from pptx.dml.color import RGBColor

P="http://schemas.openxmlformats.org/presentationml/2006/main"
MC="http://schemas.openxmlformats.org/markup-compatibility/2006"
P14="http://schemas.microsoft.com/office/powerpoint/2010/main"
P159="http://schemas.microsoft.com/office/powerpoint/2015/09/main"
out=Path(sys.argv[1])
creation_id_only="--creation-id" in sys.argv[2:]
A="http://schemas.openxmlformats.org/drawingml/2006/main"
A16="http://schemas.microsoft.com/office/drawing/2014/main"
prs=Presentation()
prs.slide_width=Inches(12)
prs.slide_height=Inches(6.75)
for x in (1,9):
    slide=prs.slides.add_slide(prs.slide_layouts[6])
    slide.background.fill.solid()
    slide.background.fill.fore_color.rgb=RGBColor(255,255,255)
    shapes=slide.shapes
    if "--group" in sys.argv[2:]:
        outer=shapes.add_group_shape()
        inner=outer.shapes.add_group_shape()
        shapes=inner.shapes
    if "--rich-text" in sys.argv[2:]:
        from pptx.util import Pt
        shape=shapes.add_textbox(Inches(1),Inches(1),Inches(10),Inches(4))
        p=shape.text_frame.paragraphs[0]
        for value,size,color,bold,italic in [("RED",48,(230,20,20),True,False),(" CYAN",36,(17,177,193),False,True)]:
            run=p.add_run()
            run.text=value
            run.font.name="Arial"
            run.font.size=Pt(size)
            run.font.bold=bold
            run.font.italic=italic
            run.font.color.rgb=RGBColor(*color)
    elif "--picture-effects" in sys.argv[2:]:
        from PIL import Image, ImageDraw
        from io import BytesIO
        picture=Image.new("RGB",(400,200),(255,255,255))
        ImageDraw.Draw(picture).rectangle((0,0,199,199), fill=(0,0,0))
        stream=BytesIO()
        picture.save(stream,format="PNG")
        stream.seek(0)
        shape=shapes.add_picture(stream,Inches(x),Inches(2),Inches(2),Inches(2))
    elif "--crop" in sys.argv[2:]:
        from PIL import Image, ImageDraw
        from io import BytesIO
        picture=Image.new("RGB",(400,200),(17,177,193))
        ImageDraw.Draw(picture).rectangle((0,0,199,199), fill=(230,20,20))
        stream=BytesIO()
        picture.save(stream,format="PNG")
        stream.seek(0)
        shape=shapes.add_picture(stream,Inches(x),Inches(2),Inches(2),Inches(2))
        shape.crop_left=0.5
    else:
        shape=shapes.add_shape(MSO_SHAPE.RECTANGLE,Inches(x),Inches(2),Inches(2),Inches(2))
        shape.fill.solid()
        shape.fill.fore_color.rgb=RGBColor(17,177,193)
        shape.line.fill.background()
    shape.name=f"Rectangle {x}" if creation_id_only else "!!DungMorphProbe"
    if "--group" in sys.argv[2:]:
        outer.name="!!DungGroupMorphProbe"
    if "--group-cache-fixture" in sys.argv[2:]:
        other=shapes.add_shape(MSO_SHAPE.RECTANGLE,Inches(5),Inches(0.5),Inches(1),Inches(1))
        other.fill.solid()
        other.fill.fore_color.rgb=RGBColor(230,20,20)
        other.line.fill.background()
with TemporaryDirectory() as td:
    source=Path(td)/"base.pptx"
    prs.save(source)
    with ZipFile(source) as src, ZipFile(out,"w") as dst:
        for entry in src.infolist():
            data=src.read(entry)
            if creation_id_only and entry.filename in ("ppt/slides/slide1.xml","ppt/slides/slide2.xml"):
                root=ET.fromstring(data)
                for prop in root.findall(".//{"+P+"}sp/{"+P+"}nvSpPr/{"+P+"}cNvPr"):
                    ext_list=ET.SubElement(prop,"{"+A+"}extLst")
                    ext=ET.SubElement(ext_list,"{"+A+"}ext",uri="{FF2B5EF4-FFF2-40B4-BE49-F238E27FC236}")
                    ET.SubElement(ext,"{"+A16+"}creationId",nsmap={"a16":A16},id="{00B10100-0000-4000-8000-000000000001}")
                data=ET.tostring(root,encoding="UTF-8",xml_declaration=True,standalone=True)
            if entry.filename=="ppt/slides/slide2.xml" and "--no-morph" not in sys.argv[2:]:
                root=ET.fromstring(data)
                ac=ET.SubElement(root,"{"+MC+"}AlternateContent",nsmap={"mc":MC,"p14":P14,"p159":P159})
                choice=ET.SubElement(ac,"{"+MC+"}Choice",Requires="p159")
                tr=ET.SubElement(choice,"{"+P+"}transition")
                tr.set("{"+P14+"}dur","2000")
                ET.SubElement(tr,"{"+P159+"}morph",option="byObject")
                fb=ET.SubElement(ac,"{"+MC+"}Fallback")
                ET.SubElement(ET.SubElement(fb,"{"+P+"}transition"),"{"+P+"}fade")
                data=ET.tostring(root,encoding="UTF-8",xml_declaration=True,standalone=True)
            if "--picture-effects" in sys.argv[2:] and entry.filename in ("ppt/slides/slide1.xml","ppt/slides/slide2.xml"):
                root=ET.fromstring(data)
                blip=root.find(".//{"+A+"}blip")
                duo=ET.SubElement(blip,"{"+A+"}duotone")
                dark=ET.SubElement(duo,"{"+A+"}srgbClr",val="F0F0F0")
                ET.SubElement(dark,"{"+A+"}shade",val="45000")
                ET.SubElement(dark,"{"+A+"}satMod",val="135000")
                ET.SubElement(duo,"{"+A+"}prstClr",val="white")
                ET.SubElement(blip,"{"+A+"}grayscl")
                if entry.filename.endswith("slide1.xml"):
                    ET.SubElement(blip,"{"+A+"}alphaModFix",amt="50000")
                data=ET.tostring(root,encoding="UTF-8",xml_declaration=True,standalone=True)
            if ("--entrance-fixture" in sys.argv[2:] or "--group-cache-fixture" in sys.argv[2:]) and entry.filename in ("ppt/slides/slide1.xml","ppt/slides/slide2.xml"):
                root=ET.fromstring(data)
                prop=root.find(".//{"+P+"}sp/{"+P+"}nvSpPr/{"+P+"}cNvPr")
                sid=prop.get("id")
                # Native main sequence, with Fade on slide 1 and Wipe on slide 2.
                filt="fade" if entry.filename.endswith("slide1.xml") else "wipe(left)"
                timing=f"""<p:timing xmlns:p="{P}"><p:tnLst><p:par><p:cTn id="1" nodeType="tmRoot"><p:childTnLst><p:seq><p:cTn id="2" nodeType="mainSeq"><p:childTnLst>
                <p:par><p:cTn id="3"><p:stCondLst><p:cond delay="indefinite"/><p:cond evt="onBegin" delay="0"><p:tn val="2"/></p:cond></p:stCondLst><p:childTnLst>
                <p:par><p:cTn id="4"><p:stCondLst><p:cond delay="0"/></p:stCondLst><p:childTnLst>
                <p:par><p:cTn id="5" nodeType="withEffect" presetClass="entr" fill="hold"><p:childTnLst>
                <p:set><p:cBhvr><p:cTn id="6" dur="1"/><p:tgtEl><p:spTgt spid="{sid}"/></p:tgtEl><p:attrNameLst><p:attrName>style.visibility</p:attrName></p:attrNameLst></p:cBhvr><p:to><p:strVal val="visible"/></p:to></p:set>
                <p:animEffect transition="in" filter="{filt}"><p:cBhvr><p:cTn id="7" dur="1000"/><p:tgtEl><p:spTgt spid="{sid}"/></p:tgtEl></p:cBhvr></p:animEffect>
                </p:childTnLst></p:cTn></p:par></p:childTnLst></p:cTn></p:par></p:childTnLst></p:cTn></p:par>
                </p:childTnLst></p:cTn></p:seq></p:childTnLst></p:cTn></p:par></p:tnLst></p:timing>"""
                timing_root=ET.fromstring(timing.encode())
                if "--group-cache-fixture" in sys.argv[2:]:
                    from copy import deepcopy
                    ns={"p":P}
                    targets=root.findall(".//p:sp/p:nvSpPr/p:cNvPr",ns)
                    main=timing_root.find(".//p:cTn[@nodeType='mainSeq']/p:childTnLst",ns)
                    group=deepcopy(main[0])
                    for node in group.findall(".//p:cTn",ns):
                        node.set("id",str(int(node.get("id"))+10))
                    conds=group.find("./p:cTn/p:stCondLst",ns)
                    for cond in list(conds):
                        if cond.get("evt")=="onBegin":conds.remove(cond)
                    group.find(".//p:cTn[@nodeType='withEffect']",ns).set("nodeType","clickEffect")
                    group.find("./p:cTn/p:childTnLst/p:par/p:cTn/p:stCondLst/p:cond",ns).set("delay","200")
                    for target in group.findall(".//p:spTgt",ns):target.set("spid",targets[1].get("id"))
                    main.append(group)
                root.append(timing_root)
                data=ET.tostring(root,encoding="UTF-8",xml_declaration=True,standalone=True)
            if "--auto-advance-fixture" in sys.argv[2:] and entry.filename=="ppt/slides/slide1.xml":
                root=ET.fromstring(data)
                ET.SubElement(root,"{"+P+"}transition",advTm="150",advClick="0")
                # Intentionally invalid timing structure, but well-formed XML.
                # The native animation parser refuses duplicate timing roots;
                # the independent slide timer must still be honored.
                ET.SubElement(root,"{"+P+"}timing")
                ET.SubElement(root,"{"+P+"}timing")
                data=ET.tostring(root,encoding="UTF-8",xml_declaration=True,standalone=True)
            dst.writestr(entry,data)
