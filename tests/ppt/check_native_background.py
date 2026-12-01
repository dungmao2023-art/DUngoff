"""Create and verify a self-contained native PPTX background regression deck."""
import argparse
import json
from io import BytesIO
from pathlib import Path
from zipfile import ZipFile
from lxml import etree as ET
from PIL import Image

P = "http://schemas.openxmlformats.org/presentationml/2006/main"
A = "http://schemas.openxmlformats.org/drawingml/2006/main"
R = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
PR = "http://schemas.openxmlformats.org/package/2006/relationships"
CT = "http://schemas.openxmlformats.org/package/2006/content-types"

def make(source, dest):
    # Slide 1: explicit embedded raster. Slide 2: inherited master RGB.
    # Use the public synthetic motion deck, never a user's source document.
    image = Image.new("RGB", (160, 90), (219, 92, 41))
    buf = BytesIO()
    image.save(buf, format="PNG")
    with ZipFile(source) as src, ZipFile(dest, "w") as dst:
        for item in src.infolist():
            data = src.read(item)
            name = item.filename
            if name in ("ppt/slides/slide1.xml", "ppt/slides/slide2.xml") or name.startswith(("ppt/slideLayouts/slideLayout", "ppt/slideMasters/slideMaster")) and name.endswith(".xml"):
                root = ET.fromstring(data)
                common = root.find(f"{{{P}}}cSld")
                if common is not None:
                    for bg in common.findall(f"{{{P}}}bg"):
                        common.remove(bg)
                    if name == "ppt/slides/slide1.xml":
                        bg = ET.Element(f"{{{P}}}bg")
                        props = ET.SubElement(bg, f"{{{P}}}bgPr")
                        fill = ET.SubElement(props, f"{{{A}}}blipFill")
                        ET.SubElement(fill, f"{{{A}}}blip", {f"{{{R}}}embed": "rIdDungBackground"})
                        ET.SubElement(ET.SubElement(fill, f"{{{A}}}stretch"), f"{{{A}}}fillRect")
                        ET.SubElement(props, f"{{{A}}}effectLst")
                        common.insert(0, bg)
                    elif name.startswith("ppt/slideMasters/"):
                        bg = ET.Element(f"{{{P}}}bg")
                        props = ET.SubElement(bg, f"{{{P}}}bgPr")
                        ET.SubElement(ET.SubElement(props, f"{{{A}}}solidFill"), f"{{{A}}}srgbClr", val="405B91")
                        ET.SubElement(props, f"{{{A}}}effectLst")
                        common.insert(0, bg)
                    data = ET.tostring(root, encoding="UTF-8", xml_declaration=True, standalone=True)
            elif name == "ppt/slides/_rels/slide1.xml.rels":
                root = ET.fromstring(data)
                ET.SubElement(root, f"{{{PR}}}Relationship", Id="rIdDungBackground", Type=R+"/image", Target="../media/dung-background.png")
                data = ET.tostring(root, encoding="UTF-8", xml_declaration=True, standalone=True)
            elif name == "[Content_Types].xml":
                root = ET.fromstring(data)
                if not any(e.get("Extension") == "png" for e in root):
                    ET.SubElement(root, f"{{{CT}}}Default", Extension="png", ContentType="image/png")
                data = ET.tostring(root, encoding="UTF-8", xml_declaration=True, standalone=True)
            dst.writestr(item, data)
        dst.writestr("ppt/media/dung-background.png", buf.getvalue())

def verify(folder):
    folder = Path(folder)
    report = json.loads((folder/"render-report.json").read_text())
    assert report["completed"] and report["slideCount"] == 2
    for index, expected in enumerate(((219, 92, 41), (64, 91, 145)), 1):
        with Image.open(folder/f"slide-{index:03d}-final.png") as image:
            rgb = image.convert("RGB")
            # Center avoids letterboxing; both moving objects are far from it.
            pixel = rgb.getpixel((rgb.width//2, rgb.height//2))
            assert max(abs(a-b) for a,b in zip(pixel, expected)) <= 3, (index,pixel,expected)
        warnings = report["slides"][index-1]["warnings"]
        assert not any("background" in w.lower() for w in warnings), warnings
    print("PASS native raster and inherited master background pixels")

if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--make", nargs=2)
    parser.add_argument("--verify")
    args = parser.parse_args()
    if args.make:
        make(*args.make)
    elif args.verify:
        verify(args.verify)
    else:
        parser.error("choose --make or --verify")
