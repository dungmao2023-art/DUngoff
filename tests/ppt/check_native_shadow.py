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
from pptx.enum.shapes import MSO_SHAPE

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
    # Separate shape tests the gradient painter and transparent color stop
    # on the same real retained renderer frame as the picture shadow.
    shape = slide.shapes.add_shape(MSO_SHAPE.RECTANGLE, Inches(1), Inches(2), Inches(2), Inches(1))
    shape.fill.background()
    shape.line.fill.background()
    sp = shape._element.spPr
    for child in list(sp):
        if child.tag.endswith("}noFill"):
            sp.remove(child)
    gradient = OxmlElement("a:gradFill")
    stops = OxmlElement("a:gsLst")
    for pos, opacity in (("0","100000"),("50000","100000"),("100000","0")):
        stop = OxmlElement("a:gs")
        stop.set("pos",pos)
        color = OxmlElement("a:srgbClr")
        color.set("val","0000FF")
        alpha = OxmlElement("a:alpha")
        alpha.set("val",opacity)
        color.append(alpha)
        stop.append(color)
        stops.append(stop)
    gradient.append(stops)
    linear = OxmlElement("a:lin")
    linear.set("ang","0")
    linear.set("scaled","1")
    gradient.append(linear)
    # DrawingML fill precedes the line and effects.
    line = sp.find("{http://schemas.openxmlformats.org/drawingml/2006/main}ln")
    if line is None: sp.append(gradient)
    else: sp.insert(sp.index(line),gradient)
    # Single-run text box with visible offset; the actual reference deck
    # uses this same supported rPr/effectLst/outerShdw structure.
    textbox = slide.shapes.add_textbox(Inches(6), Inches(2), Inches(2), Inches(1.5))
    tf = textbox.text_frame
    tf.margin_left = tf.margin_right = tf.margin_top = tf.margin_bottom = 0
    run = tf.paragraphs[0].add_run()
    run.text = "HH"
    from pptx.util import Pt
    run.font.name = "DejaVu Sans"
    run.font.size = Pt(54)
    run.font.color.rgb = RGBColor(0,0,255)
    text_effects = OxmlElement("a:effectLst")
    from copy import deepcopy
    text_effects.append(deepcopy(shadow))
    run._r.get_or_add_rPr().append(text_effects)
    # Compare the same green rectangle with two authored corner radii.
    for x,adj in ((1,0.5),(4,0.05)):
        rounded = slide.shapes.add_shape(MSO_SHAPE.ROUNDED_RECTANGLE, Inches(x), Inches(4), Inches(2), Inches(1))
        rounded.adjustments[0] = adj
        rounded.fill.solid()
        rounded.fill.fore_color.rgb = RGBColor(0,160,0)
        rounded.line.fill.background()
    deck.save(dest)

def verify(folder):
    folder = Path(folder)
    report = json.loads((folder/"render-report.json").read_text())
    assert report["completed"] and report["slideCount"] == 1
    assert report["captureSpace"] == "slide-pixels", "QA must sample slide coordinates, not the window"
    frame = next(f for f in report["slides"][0]["frames"] if f["file"] == "slide-001-final.png")
    assert frame["saved"] and frame["width"] > 0 and frame["height"] > 0, frame
    assert 0 <= frame["slideCropX"] and frame["slideCropX"] + frame["width"] <= frame["windowWidth"], frame
    assert 0 <= frame["slideCropY"] and frame["slideCropY"] + frame["height"] <= frame["windowHeight"], frame
    assert not any("shadow" in w.lower() for w in report["slides"][0]["warnings"]), report
    with Image.open(folder/"slide-001-final.png") as raw:
        im = raw.convert("RGB")
        assert im.size == (frame["width"], frame["height"]), (im.size, frame)
        assert abs(im.width - im.height * 16/9) <= 4, ("slide aspect ratio", im.size)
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
        blue = pixel(1.25,2.5)
        fading = pixel(2.85,2.5)
        assert blue[0]<20 and blue[1]<20 and blue[2]>235, ("opaque gradient stop",blue)
        assert fading[0]>180 and fading[1]>180 and fading[2]>235, ("transparent gradient stop",fading)
        assert not any("gradient" in w.lower() for w in report["slides"][0]["warnings"]), report
        # Count actual dark shadow pixels in the text region, not glyph
        # foreground (blue). A glyph mask must leave most of the box white.
        box = im.crop((round(im.width*6/10),round(im.height*2/5.625),
                       round(im.width*8.4/10),round(im.height*3.5/5.625)))
        colors = list(box.getdata())
        dark = sum(1 for r,g,b in colors if max(r,g,b)<210 and max(r,g,b)-min(r,g,b)<8)
        white = sum(1 for r,g,b in colors if min(r,g,b)>245)
        assert dark>30 and white>len(colors)*0.4, ("text shadow glyph mask",dark,white)
        # Same local coordinate, different authored corner adjustments.
        big_corner = pixel(1.06,4.06)
        small_corner = pixel(4.06,4.06)
        center = pixel(2,4.5)
        small_center = pixel(5,4.5)
        assert min(big_corner)>240, ("large corner should be transparent",big_corner)
        assert small_corner[1]>120 and small_corner[0]<30 and small_corner[2]<30, ("small corner should be green",small_corner)
        assert center[1]>120 and center[0]<30 and center[2]<30, ("rounded rectangle center",center)
        assert small_center[1]>120 and small_center[0]<30 and small_center[2]<30, ("small rounded rectangle center",small_center)
    print("PASS retained native picture shadow, transparency mask and bounded extent")

if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("--make")
    p.add_argument("--verify")
    args = p.parse_args()
    if args.make: make(args.make)
    elif args.verify: verify(args.verify)
    else: p.error("choose --make or --verify")
