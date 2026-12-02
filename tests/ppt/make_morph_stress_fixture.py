"""Synthetic 11-slide playback stress fixture; no user artwork or text."""
from pathlib import Path
from copy import deepcopy
from io import BytesIO
from PIL import Image, ImageDraw
import sys
import tempfile
from zipfile import ZipFile
from lxml import etree as ET
from pptx import Presentation
from pptx.enum.shapes import MSO_SHAPE, MSO_CONNECTOR
from pptx.dml.color import RGBColor
from pptx.util import Inches, Pt

P = "http://schemas.openxmlformats.org/presentationml/2006/main"
A = "http://schemas.openxmlformats.org/drawingml/2006/main"
A16 = "http://schemas.microsoft.com/office/drawing/2014/main"
MC = "http://schemas.openxmlformats.org/markup-compatibility/2006"
P14 = "http://schemas.microsoft.com/office/powerpoint/2010/main"
P159 = "http://schemas.microsoft.com/office/powerpoint/2015/09/main"
F = "fade"
# Same timing categories as a demanding real-world presentation, but all
# shapes, names, and text below are generated solely for this public fixture.
EFFECTS = [
    [], [(F,0,500)], [(F,0,1000),(F,500,500),(F,500,1000),(F,1000,500),(F,1000,1000)],
    [(F,0,500)], [], [("wipe(left)",0,1000),(F,500,500)],
    [(F,0,500),("wipe(left)",0,500),("wipe(up)",500,500),("wipe(up)",500,500),(F,1000,500),(F,1000,500)],
    [], [("wipe(left)",0,1000),(F,500,500),("grow",0,1000)], [], []
]

def sub(parent, tag, **attrs):
    return ET.SubElement(parent, "{"+P+"}"+tag, {k:str(v) for k,v in attrs.items()})

def timing(root, specs):
    counter = 0
    def node(parent, **attrs):
        nonlocal counter
        counter += 1
        return sub(parent,"cTn",id=counter,**attrs)
    def delay(parent, value):
        sub(sub(parent,"stCondLst"),"cond",delay=value)
    def par(parent, **attrs):
        return node(sub(parent,"par"),**attrs)
    def child(parent):
        return sub(parent,"childTnLst")
    def behavior(leaf, shape, duration, prop=None, visibility=False):
        b = sub(leaf,"cBhvr")
        n = node(b,dur=duration,**({"fill":"hold"} if visibility or prop else {}))
        if visibility:
            delay(n,0)
        sub(sub(b,"tgtEl"),"spTgt",spid=shape)
        if prop:
            sub(sub(b,"attrNameLst"),"attrName").text = prop
    t = sub(root,"timing")
    root_node = par(sub(t,"tnLst"),dur="indefinite",restart="never",nodeType="tmRoot")
    seq = sub(child(root_node),"seq",concurrent="1",nextAc="seek")
    main = node(seq,dur="indefinite",nodeType="mainSeq")
    group = par(child(main),fill="hold")
    st = sub(group,"stCondLst")
    sub(st,"cond",delay="indefinite")
    sub(sub(st,"cond",evt="onBegin",delay="0"),"tn",val=main.get("id"))
    wrapper = par(child(group),fill="hold")
    delay(wrapper,0)
    effects = child(wrapper)
    for shape,(kind,start,duration) in specs:
        e = par(effects,presetID=31 if kind=="grow" else 10 if kind==F else 22,
                presetClass="entr",presetSubtype="0",fill="hold",nodeType="withEffect")
        delay(e,start)
        leaves = child(e)
        leaf = sub(leaves,"set")
        behavior(leaf,shape,1,"style.visibility",True)
        sub(sub(leaf,"to"),"strVal",val="visible")
        if kind=="grow":
            for prop,first,last,typ in [("ppt_w","0","#ppt_w","strVal"),
                                       ("ppt_h","0","#ppt_h","strVal"),
                                       ("style.rotation","90","0","fltVal")]:
                leaf = sub(leaves,"anim",calcmode="lin",valueType="num")
                behavior(leaf,shape,duration,prop)
                points = sub(leaf,"tavLst")
                sub(sub(sub(points,"tav",tm="0"),"val"),"fltVal",val=first)
                sub(sub(sub(points,"tav",tm="100000"),"val"),typ,val=last)
        behavior(sub(leaves,"animEffect",transition="in",filter=F if kind=="grow" else kind),shape,duration)
    for tag,event in [("prevCondLst","onPrev"),("nextCondLst","onNext")]:
        sub(sub(sub(sub(seq,tag),"cond",evt=event,delay="0"),"tgtEl"),"sldTgt")

def rich_assets(slide, i):
    # Public synthetic artwork, never copied from the private reference.
    # Mix transparency, changing resolution, crop and partial off-slide bounds.
    image = Image.new("RGBA", (128, 192), (0,0,0,0))
    painter = ImageDraw.Draw(image)
    painter.rounded_rectangle((4,4,123,187), radius=20, fill=(24,94,128,220))
    painter.ellipse((16,20,111,115), fill=(235,185,80,255))
    painter.polygon([(12,172),(64,75),(116,172)], fill=(40,156,120,255))
    if i in (6,7):
        # Independent synthetic art at near-identical source resolutions.
        # Test a tall image initially entirely below the viewport, then
        # moving into it, without explicit !! names or a shared media hash.
        # Sizes are stress-test values, not copied user content.
        image = image.resize((1268,2472), Image.Resampling.BICUBIC)
        if i == 7:
            image = image.resize((1269,2473), Image.Resampling.LANCZOS)
    buf = BytesIO()
    image.save(buf, format="PNG")
    buf.seek(0)
    if i in (6,7):
        pos = (3.7,8.1,11.2,21.8) if i==6 else (.1,.3,7.2,14.0)
        picture = slide.shapes.add_picture(buf, *(Inches(value) for value in pos))
        picture.name = "Large illustration %d"%(i+1)
        picture.rotation = 2.5
    else:
        picture = slide.shapes.add_picture(buf, Inches(10.0-i*.25), Inches(-.8+i*.22),
                                           Inches(2.1+i*.04), Inches(3.0))
        picture.name = "!!Synthetic illustration"
        picture.rotation = (i*7)%30
        picture.crop_top = .03
        picture.crop_bottom = .04
    if i in (1,2,6):
        group = slide.shapes.add_group_shape()
        group.name = "!!Grouped diagram"
        box = group.shapes.add_shape(MSO_SHAPE.ROUNDED_RECTANGLE,
            Inches(5.2), Inches(2.0+i*.07), Inches(1.8), Inches(.9))
        box.name = "Group background"
        box.fill.solid()
        box.fill.fore_color.rgb = RGBColor(226,236,246)
        box.line.fill.background()
        inner = group.shapes.add_group_shape()
        inner.name = "Nested label"
        label = inner.shapes.add_textbox(Inches(5.35), Inches(2.15+i*.07),
                                          Inches(1.5), Inches(.5))
        label.name = "Grouped text"
        p = label.text_frame.paragraphs[0]
        p.text = "Diagram %02d"%(i+1)
        p.font.name = "Arial"
        p.font.size = Pt(15)
        line = slide.shapes.add_connector(MSO_CONNECTOR.STRAIGHT,
            Inches(7.2), Inches(2.45+i*.07), Inches(8.0), Inches(2.45+i*.07))
        line.name = "!!Diagram line"
        line.rotation = 90 if i % 2 else 270
        line.line.color.rgb = RGBColor(24,94,128)

# Match the reference's top-level object counts without copying its
# artwork, text, coordinates or theme. The extra content stresses both
# independent sprite rendering and native multi-run text preservation.
RICH_OBJECT_COUNTS = [7,10,14,12,10,11,13,7,12,10,5]

def fill_rich_objects(slide, i):
    target = RICH_OBJECT_COUNTS[i]
    count = len(slide.shapes)
    for j in range(max(0,target-count)):
        x = 0.45 + (j%4)*2.6
        y = 2.65 + (j//4)*.62 + (i%3)*.07
        label = slide.shapes.add_textbox(Inches(x), Inches(y), Inches(2.35), Inches(.52))
        label.name = "!!Synthetic detail %02d"%(j+1)
        p = label.text_frame.paragraphs[0]
        a = p.add_run()
        a.text = "Section %02d: "%(j+1)
        a.font.bold = True
        a.font.color.rgb = RGBColor(24,94,128)
        b = p.add_run()
        b.text = "Note %02d"%(i+1)
        b.font.italic = True
        p.font.name = "Arial"
        p.font.size = Pt(12)
    assert len(slide.shapes) >= target

def representative_parts(root, part):
    # Stable creationId, but deliberately different names on each slide:
    # matching by explicit !! name alone must not pass this fixture.
    for index, role in enumerate(("!!Moving card", "!!Title"), 1):
        props = root.xpath("//*[local-name()='cNvPr'][@name=$name]", name=role)
        assert len(props) == 1
        prop = props[0]
        prop.set("name", f"Representative {index} slide {part+1}")
        ext_list = ET.SubElement(prop, "{"+A+"}extLst")
        ext = ET.SubElement(ext_list, "{"+A+"}ext",
                            uri="{FF2B5EF4-FFF2-40B4-BE49-F238E27FC236}")
        ET.SubElement(ext, "{"+A16+"}creationId", nsmap={"a16":A16},
                      id="{00B10100-0000-4000-8000-%012d}" % index)
    # Reuse a generated image relationship already owned by this slide.
    # A true picture background tests rendering separately from picture nodes.
    bg = root.find(".//{"+P+"}bgPr")
    picture_blip = root.find(".//{"+P+"}pic/{"+P+"}blipFill/{"+A+"}blip")
    assert bg is not None and picture_blip is not None
    for child in list(bg):
        bg.remove(child)
    fill = ET.SubElement(bg, "{"+A+"}blipFill")
    blip = deepcopy(picture_blip)
    fill.append(blip)
    ET.SubElement(blip, "{"+A+"}grayscl")
    duo = ET.SubElement(blip, "{"+A+"}duotone")
    ET.SubElement(duo, "{"+A+"}srgbClr", val="B3C6CE")
    ET.SubElement(duo, "{"+A+"}srgbClr", val="F8FAFC")
    ET.SubElement(blip, "{"+A+"}alphaModFix", amt="85000")
    ET.SubElement(fill, "{"+A+"}srcRect")
    ET.SubElement(ET.SubElement(fill, "{"+A+"}stretch"), "{"+A+"}fillRect")
    ET.SubElement(bg, "{"+A+"}effectLst")


def make(out, rich=False):
    prs = Presentation()
    prs.slide_width, prs.slide_height = Inches(13.333333), Inches(7.5)
    plan = []
    for i,effects in enumerate(EFFECTS):
        slide = prs.slides.add_slide(prs.slide_layouts[6])
        slide.background.fill.solid()
        slide.background.fill.fore_color.rgb = RGBColor(255,255,255)
        # Force the same object identity across slides, including an object
        # moving from outside the viewport and changing size and rotation.
        mover = slide.shapes.add_shape(MSO_SHAPE.RECTANGLE,
            Inches(-2 if i==0 else 0.5+i*0.8), Inches(1+i*0.1),
            Inches(1.4+i*0.12), Inches(1.5))
        mover.name = "!!Moving card"
        mover.fill.solid()
        mover.fill.fore_color.rgb = RGBColor(38,99,170)
        mover.line.fill.background()
        mover.rotation = i*5
        title = slide.shapes.add_textbox(Inches(0.6), Inches(0.2), Inches(9), Inches(0.6))
        title.name = "!!Title"
        p = title.text_frame.paragraphs[0]
        first = p.add_run()
        first.text = "Morph test - "
        second = p.add_run()
        second.text = "slide %02d"%(i+1)
        second.font.bold = True
        p.font.name = "Arial"
        p.font.size = Pt(([7, 96, 28, 84, 18, 88, 28, 84, 18, 88, 24][i]) if rich else 24)
        if rich:
            title.height = Inches(2.1)
            title.top = Inches(-.5 if i == 0 else .15)
        ids = []
        for j, effect in enumerate(effects):
            box = slide.shapes.add_shape(MSO_SHAPE.RECTANGLE,
                Inches(0.7+j*1.9), Inches(4.5), Inches(1.4), Inches(0.9))
            box.name = "Entrance %d-%d"%(i,j)
            box.fill.solid()
            box.fill.fore_color.rgb = RGBColor(180,70+j*20,65)
            box.line.fill.background()
            ids.append((box.shape_id,effect))
        plan.append(ids)
        if rich:
            rich_assets(slide, i)
            fill_rich_objects(slide, i)
    out = Path(out)
    out.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        base = Path(tmp)/"base.pptx"
        prs.save(base)
        with ZipFile(base) as source, ZipFile(out,"w") as dest:
            for entry in source.infolist():
                data = source.read(entry)
                if entry.filename.startswith("ppt/slides/slide") and entry.filename.endswith(".xml"):
                    part = int(Path(entry.filename).stem[5:])-1
                    root = ET.fromstring(data)
                    if rich:
                        representative_parts(root, part)
                    if part==0:
                        sub(root,"transition",advTm="0",advClick="0")
                    else:
                        ac = ET.SubElement(root,"{"+MC+"}AlternateContent",nsmap={"mc":MC,"p14":P14,"p159":P159})
                        choice = ET.SubElement(ac,"{"+MC+"}Choice",Requires="p159")
                        tr = sub(choice,"transition")
                        tr.set("{"+P14+"}dur","2000")
                        ET.SubElement(tr,"{"+P159+"}morph",option="byObject")
                        sub(sub(ET.SubElement(ac,"{"+MC+"}Fallback"),"transition"),"fade")
                    if plan[part]:
                        timing(root,plan[part])
                    data = ET.tostring(root,encoding="UTF-8",xml_declaration=True,standalone=True)
                dest.writestr(entry,data)
    with ZipFile(out) as check:
        assert check.testzip() is None
        counts = []
        for i in range(1,12):
            root = ET.fromstring(check.read("ppt/slides/slide%d.xml"%i))
            counts.append(len(root.xpath("//*[local-name()='cTn'][@presetClass='entr']")))
        assert counts == [len(x) for x in EFFECTS] and sum(counts)==18
        if rich:
            actual = [len(ET.fromstring(check.read("ppt/slides/slide%d.xml"%i)).xpath(
                "//*[local-name()='spTree']/*[not(local-name()='nvGrpSpPr' or local-name()='grpSpPr')]"))
                for i in range(1,12)]
            assert all(a>=b for a,b in zip(actual,RICH_OBJECT_COUNTS)),actual
            for i in range(1,12):
                root = ET.fromstring(check.read("ppt/slides/slide%d.xml"%i))
                assert len(root.findall(".//{"+A16+"}creationId")) == 2
                assert len(root.findall(".//{"+P+"}bgPr/{"+A+"}blipFill/{"+A+"}blip/{"+A+"}duotone")) == 1
                assert not root.xpath("//*[local-name()='cNvPr'][@name='!!Moving card' or @name='!!Title']")
            print("Rich fixture: creationId pairs, changing font sizes, picture background effects and rotated connectors")
            print("Rich fixture top-level objects:", actual)
    print("Synthetic fixture: 11 slides, 10 Morph, 18 entrances:",out)

if __name__=="__main__":
    make(sys.argv[1], rich='--rich' in sys.argv[2:])
