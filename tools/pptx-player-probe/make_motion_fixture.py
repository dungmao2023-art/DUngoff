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
prs=Presentation()
prs.slide_width=Inches(12)
prs.slide_height=Inches(6.75)
for x in (1,9):
    slide=prs.slides.add_slide(prs.slide_layouts[6])
    slide.background.fill.solid()
    slide.background.fill.fore_color.rgb=RGBColor(255,255,255)
    shape=slide.shapes.add_shape(MSO_SHAPE.RECTANGLE,Inches(x),Inches(2),Inches(2),Inches(2))
    shape.name="!!DungMorphProbe"
    shape.fill.solid()
    shape.fill.fore_color.rgb=RGBColor(17,177,193)
    shape.line.fill.background()
with TemporaryDirectory() as td:
    source=Path(td)/"base.pptx"
    prs.save(source)
    with ZipFile(source) as src, ZipFile(out,"w") as dst:
        for entry in src.infolist():
            data=src.read(entry)
            if entry.filename=="ppt/slides/slide2.xml":
                root=ET.fromstring(data)
                ac=ET.SubElement(root,"{"+MC+"}AlternateContent",nsmap={"mc":MC,"p14":P14,"p159":P159})
                choice=ET.SubElement(ac,"{"+MC+"}Choice",Requires="p159")
                tr=ET.SubElement(choice,"{"+P+"}transition")
                tr.set("{"+P14+"}dur","2000")
                ET.SubElement(tr,"{"+P159+"}morph",option="byObject")
                fb=ET.SubElement(ac,"{"+MC+"}Fallback")
                ET.SubElement(ET.SubElement(fb,"{"+P+"}transition"),"{"+P+"}fade")
                data=ET.tostring(root,encoding="UTF-8",xml_declaration=True,standalone=True)
            dst.writestr(entry,data)
