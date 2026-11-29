"""Synthetic 11-slide playback stress fixture; no user artwork or text."""
from pathlib import Path
import sys
import tempfile
from zipfile import ZipFile
from lxml import etree as ET
from pptx import Presentation
from pptx.enum.shapes import MSO_SHAPE
from pptx.dml.color import RGBColor
from pptx.util import Inches, Pt

P = "http://schemas.openxmlformats.org/presentationml/2006/main"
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

def make(out):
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
        p.text = "Morph test - slide %02d"%(i+1)
        p.font.name = "Arial"
        p.font.size = Pt(24)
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
    print("Synthetic fixture: 11 slides, 10 Morph, 18 entrances:",out)

if __name__=="__main__":
    make(sys.argv[1])
