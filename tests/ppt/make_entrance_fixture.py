"""Standalone automatic entrance fixture using existing Dũng Office OOXML timing author."""
import sys
from pathlib import Path
from tempfile import TemporaryDirectory
from zipfile import ZipFile
from lxml import etree as ET
from pptx import Presentation
from pptx.util import Inches
from pptx.enum.shapes import MSO_SHAPE
from pptx.dml.color import RGBColor
sys.path.insert(0,str(Path(__file__).resolve().parents[2]/"tests"/"ppt"))
from make_morph_stress_fixture import timing

out=Path(sys.argv[1])
prs=Presentation()
prs.slide_width=Inches(12)
prs.slide_height=Inches(6.75)
spec=[]
for i in range(2):
    slide=prs.slides.add_slide(prs.slide_layouts[6])
    slide.background.fill.solid()
    slide.background.fill.fore_color.rgb=RGBColor(255,255,255)
    if i==0: continue
    for x,color,kind in [(1,(210,35,40),"wipe(left)"),(5,(30,80,210),"fade"),(9,(20,150,60),"grow")]:
        shape=slide.shapes.add_shape(MSO_SHAPE.RECTANGLE,Inches(x),Inches(2),Inches(1.8),Inches(2))
        shape.fill.solid()
        shape.fill.fore_color.rgb=RGBColor(*color)
        shape.line.fill.background()
        spec.append((shape.shape_id,(kind,0,2000)))
with TemporaryDirectory() as td:
    p=Path(td)/"base.pptx"
    prs.save(p)
    with ZipFile(p) as src,ZipFile(out,"w") as dst:
        for entry in src.infolist():
            data=src.read(entry)
            if entry.filename=="ppt/slides/slide2.xml":
                root=ET.fromstring(data)
                timing(root,spec)
                data=ET.tostring(root,encoding="UTF-8",xml_declaration=True,standalone=True)
            dst.writestr(entry,data)
