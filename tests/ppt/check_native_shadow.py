"""Synthetic pixel acceptance for retained native picture outer shadows."""
import argparse
import json
from pathlib import Path
from io import BytesIO
from PIL import Image, ImageDraw
from pptx import Presentation
from pptx.util import Inches
from pptx.oxml.xmlchemy import OxmlElement
from pptx.dml.color import RGBColor

def make(dest):
    deck = Presentation()
    deck.slide_width = Inches(10)
    deck.slide_height = Inches(5.625)
    slide = deck.slides.add_slide(deck.slide_layouts[6])
    slide.background.fill.solid()
    slide.background.fill.fore_color.rgb = RGBColor(255,255,255)
    image = Image.new("RGBA", (128,128), (0,0,0,0))
    ImageDraw.Draw(image).rectangle((0,64,127,127), fill=(220,40,40,255))
    buf = BytesIO()
    image.save(buf, format="PNG")
    buf.seek(0)
    picture = slide.shapes.add_picture(buf, Inches(4), Inches(2), Inches(1), Inches(1))
    effects = OxmlElement("a:effectLst")
    shadow = OxmlElement("a:outerShdw")
    for key,value in {"blurRad":"36576","dist":"274320","dir":"0","algn":"tl","rotWithShape":"0"}.items():
        shadow.set(key,value)
    color = OxmlElement("a:srgbClr")
    color.set("val","000000")
    alpha = OxmlElement("a:alpha")
    alpha.set("val","70000")
    color.append(alpha)
    shadow.append(color)
    effects.append(shadow)
    picture._element.spPr.append(effects)
    deck.save(dest)

def verify(folder):
    folder = Path(folder)
    report = json.loads((folder/"render-report.json").read_text())
    assert report["completed"] and report["slideCount"] == 1
    assert not any("shadow" in w.lower() for w in report["slides"][0]["warnings"]), report
    with Image.open(folder/"slide-001-final.png") as raw:
        im = raw.convert("RGB")
        def pixel(x,y):
            return im.getpixel((round(im.width*x/10),round(im.height*y/5.625)))
        red = pixel(4.5,2.75)
        dark = pixel(5.15,2.75)
        clear = pixel(5.15,2.25)
        outside = pixel(5.7,2.75)
        assert red[0]>190 and red[1]<70 and red[2]<70, red
        assert max(dark)<180, ("shadow outside source",dark)
        assert min(clear)>235, ("transparent source must not cast rectangle shadow",clear)
        assert min(outside)>245, ("shadow outside bounds",outside)
    print("PASS retained native picture shadow, transparency mask and bounded extent")

if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("--make")
    p.add_argument("--verify")
    args = p.parse_args()
    if args.make: make(args.make)
    elif args.verify: verify(args.verify)
    else: p.error("choose --make or --verify")
