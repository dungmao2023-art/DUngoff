# SPDX-License-Identifier: MPL-2.0
"""Standalone UNO capability probes, not proof of live LOK editing.

Every case creates a new synthetic document and verifies saved OOXML.
Failure in one case does not hide results for the others.
"""
import os
import pathlib
import subprocess
import tempfile
import time
import uuid
import zipfile
import xml.etree.ElementTree as ET
import sys
import traceback

prog = pathlib.Path(os.environ["DUNG_PROGRAM_DIR"]).resolve(strict=True)
sys.path.insert(0, str(prog))
import uno
from com.sun.star.beans import PropertyValue

W = "{http://schemas.openxmlformats.org/wordprocessingml/2006/main}"
X = "{http://schemas.openxmlformats.org/spreadsheetml/2006/main}"
P = "{http://schemas.openxmlformats.org/presentationml/2006/main}"


def pv(name, value):
    p = PropertyValue()
    p.Name, p.Value = name, value
    return p


def save(doc, path, fmt):
    doc.storeToURL(uno.systemPathToFileUrl(str(path)), (pv("FilterName", fmt),))


def require(ok, message):
    if not ok:
        raise AssertionError(message)


def split(doc, root):
    table = doc.createInstance("com.sun.star.text.TextTable")
    table.initialize(2, 2)
    doc.Text.insertTextContent(doc.Text.createTextCursor(), table, False)
    table.getCellByName("A1").String = "KEEP_A"
    table.getCellByName("B2").String = "KEEP_B"
    cursor = table.createCursorByCellName("A1")
    require(cursor.splitRange(2, False), "splitRange returned false")
    path = root / "split.docx"
    save(doc, path, "MS Word 2007 XML")
    with zipfile.ZipFile(path) as z:
        xml = ET.fromstring(z.read("word/document.xml"))
    require(len(list(xml.iter(W+"tc"))) > 4, "no additional cell")
    text = "".join(n.text or "" for n in xml.iter(W+"t"))
    require("KEEP_A" in text and "KEEP_B" in text, "cell contents lost")


def toc(doc, root):
    text = doc.Text
    cursor = text.createTextCursor()
    # The installed engine may call its body style "Body Text" or use a
    # localized name. Capture the actual default before changing the heading.
    body_style = cursor.ParaStyleName
    styles = doc.StyleFamilies.getByName("ParagraphStyles")
    require(styles.hasByName(body_style), "default paragraph style unavailable: " + str(body_style))
    print("TOC: initial paragraph style", body_style, flush=True)
    print("TOC: create heading", flush=True)
    text.insertString(cursor, "HEADING_PROBE", False)
    cursor.gotoStart(False)
    cursor.ParaStyleName = "Heading 1"
    cursor.gotoEnd(False)
    print("TOC: separate paragraph", flush=True)
    text.insertControlCharacter(cursor, uno.getConstantByName("com.sun.star.text.ControlCharacter.PARAGRAPH_BREAK"), False)
    cursor.gotoEnd(False)
    cursor.ParaStyleName = body_style
    require(cursor.ParaStyleName == body_style, "body style not restored")
    print("TOC: create index", flush=True)
    index = doc.createInstance("com.sun.star.text.ContentIndex")
    print("TOC: attach index", flush=True)
    text.insertTextContent(cursor, index, False)
    index.CreateFromOutline = True
    print("TOC: update index", flush=True)
    index.update()
    path = root / "toc.docx"
    save(doc, path, "MS Word 2007 XML")
    with zipfile.ZipFile(path) as z:
        xml = ET.fromstring(z.read("word/document.xml"))
    require(any("TOC" in (n.text or "") for n in xml.iter(W+"instrText")), "missing real TOC field")
    require(sum("HEADING_PROBE" in (n.text or "") for n in xml.iter(W+"t")) >= 2, "heading absent from TOC result")


def validation(doc, root):
    sh = doc.Sheets.getByIndex(0)
    sh.getCellRangeByName("A1").String = "001"
    sh.getCellRangeByName("B1").String = "Đạt"
    sh.getCellRangeByName("D1").String = "Đạt"
    sh.getCellRangeByName("D2").String = "Chờ"
    cells = sh.getCellRangeByName("B1:B2")
    rule = cells.Validation
    rule.Type = uno.Enum("com.sun.star.sheet.ValidationType", "LIST")
    rule.setFormula1("$D$1:$D$2")
    rule.IgnoreBlankCells = True
    rule.ShowErrorMessage = True
    rule.ErrorAlertStyle = uno.Enum("com.sun.star.sheet.ValidationAlertStyle", "STOP")
    cells.Validation = rule
    cp = cells.CellProtection
    cp.IsLocked = False
    cells.CellProtection = cp
    sh.protect("")
    require(sh.isProtected(), "sheet not protected")
    path = root / "validation.xlsx"
    save(doc, path, "Calc MS Excel 2007 XML")
    with zipfile.ZipFile(path) as z:
        xml = ET.fromstring(z.read("xl/worksheets/sheet1.xml"))
    dv = next(iter(xml.iter(X+"dataValidation")), None)
    require(dv is not None and dv.get("type") == "list" and dv.get("sqref") == "B1:B2", "validation missing")
    require(dv.get("allowBlank") in ("1", "true") and dv.get("showErrorMessage") in ("1", "true"), "validation policy lost")
    require(dv.get("errorStyle", "stop") == "stop", "stop policy lost")
    require(next(iter(xml.iter(X+"sheetProtection")), None) is not None, "protection lost")


def pivot(doc, root):
    sh = doc.Sheets.getByIndex(0)
    sh.getCellRangeByName("A1:B4").setDataArray((("Category", "Amount"), ("A", 12), ("B", 34), ("A", 8)))
    tables = sh.getDataPilotTables()
    desc = tables.createDataPilotDescriptor()
    desc.setSourceRange(sh.getCellRangeByName("A1:B4").getRangeAddress())
    fields = desc.getDataPilotFields()
    fields.getByIndex(0).Orientation = uno.Enum("com.sun.star.sheet.DataPilotFieldOrientation", "ROW")
    data = fields.getByIndex(1)
    data.Orientation = uno.Enum("com.sun.star.sheet.DataPilotFieldOrientation", "DATA")
    data.Function = uno.Enum("com.sun.star.sheet.GeneralFunction", "SUM")
    tables.insertNewByName("DungPivot", sh.getCellRangeByName("F1").getCellAddress(), desc)
    require(tables.hasByName("DungPivot"), "pivot missing in model")
    path = root / "pivot.xlsx"
    save(doc, path, "Calc MS Excel 2007 XML")
    with zipfile.ZipFile(path) as z:
        require(any(n.startswith("xl/pivotTables/pivotTable") and n.endswith(".xml") for n in z.namelist()), "no real pivot")
        require(any(n.startswith("xl/pivotCache/pivotCacheDefinition") and n.endswith(".xml") for n in z.namelist()), "no pivot cache")


def chart_edit(doc, root):
    """Standalone UNO only: resolve a chart by sheet/name/source, not title."""
    from com.sun.star.awt import Rectangle
    from com.sun.star.table import CellRangeAddress
    import hashlib

    c = "{http://schemas.openxmlformats.org/drawingml/2006/chart}"
    drawing = "{http://schemas.openxmlformats.org/drawingml/2006/main}"

    def inspect(path):
        result = []
        with zipfile.ZipFile(path) as z:
            for name in z.namelist():
                if not (name.startswith("xl/charts/chart") and name.endswith(".xml")):
                    continue
                xml = ET.fromstring(z.read(name))
                title = "".join(n.text or "" for t in xml.iter(c+"title")
                                for n in t.iter(drawing+"t"))
                kinds = tuple(n.tag for p in xml.iter(c+"plotArea")
                              for n in p if n.tag.endswith("Chart"))
                refs = tuple(sorted(n.text for n in xml.iter(c+"f") if n.text))
                result.append((title, kinds, refs))
        return sorted(result)

    def ranges(chart):
        return tuple((r.Sheet, r.StartColumn, r.StartRow, r.EndColumn, r.EndRow)
                     for r in chart.Ranges)

    def resolve(sheet, name, expected):
        require(doc.Sheets.hasByName(sheet), "stale sheet")
        charts = doc.Sheets.getByName(sheet).Charts
        require(charts.hasByName(name), "stale chart")
        chart = charts.getByName(name)
        require(ranges(chart) == expected, "stale source")
        return chart.EmbeddedObject

    sheet = doc.Sheets.getByIndex(0)
    sheet.Name = "Sales"
    doc.Sheets.insertNewByName("Other", 1)
    for i in range(2):
        sh = doc.Sheets.getByIndex(i)
        sh.getCellRangeByName("A1:C4").setDataArray(
            (("Category", "Sales", "Other"), ("A", 12, 24), ("B", 34, 68), ("C", 56, 112)))
        sh.getCellRangeByName("D2").Formula = "=SUM(B2:B4)"
        for j in range(2 if i == 0 else 1):
            addr = CellRangeAddress()
            addr.Sheet = i
            addr.StartColumn = 0 if j == 0 else 2
            addr.EndColumn = 1 if j == 0 else 2
            addr.StartRow, addr.EndRow = 0, 3
            name = "Chart_%d_%d" % (i, j)
            sh.Charts.addNewByName(name, Rectangle(2000, 2000+j*8000, 10000, 6500),
                                   (addr,), True, j == 0)
            chart = sh.Charts.getByName(name).EmbeddedObject
            chart.HasMainTitle = True
            chart.Title.String = "Duplicate title"
            chart.Diagram = chart.createInstance("com.sun.star.chart.BarDiagram")
    original, edited = root/"chart-before.xlsx", root/"chart-after.xlsx"
    save(doc, original, "Calc MS Excel 2007 XML")
    before = hashlib.sha256(original.read_bytes()).hexdigest()
    initial = inspect(original)
    require(len(initial) == 3 and all(x[0] == "Duplicate title" for x in initial),
            "fixture charts missing")
    expected = ranges(sheet.Charts.getByName("Chart_0_0"))
    for invalid in (("Missing", "Chart_0_0", expected),
                    ("Sales", "Missing", expected),
                    ("Sales", "Chart_0_0", ((0, 1, 1, 2, 2),))):
        try:
            resolve(*invalid)
        except AssertionError:
            continue
        raise AssertionError("stale chart target accepted")
    chart = resolve("Sales", "Chart_0_0", expected)
    chart.Diagram = chart.createInstance("com.sun.star.chart.LineDiagram")
    chart.Title.String = "Only this chart changed"
    save(doc, edited, "Calc MS Excel 2007 XML")
    final = inspect(edited)
    changed = [x for x in final if x[0] == "Only this chart changed"]
    require(len(changed) == 1 and c+"lineChart" in changed[0][1], "wrong chart type/title")
    refs = changed[0][2]
    require(len([x for x in initial if x[2] == refs]) == 1, "ambiguous source identity")
    require([x for x in final if x[0] == "Duplicate title"] ==
            [x for x in initial if x[2] != refs], "another chart was changed")
    require(hashlib.sha256(original.read_bytes()).hexdigest() == before, "original changed")
    with zipfile.ZipFile(edited) as z:
        for i in (1, 2):
            xml = ET.fromstring(z.read("xl/worksheets/sheet%d.xml" % i))
            cells = [n for n in xml.iter(X+"c") if n.get("r") == "D2"]
            require(len(cells) == 1 and cells[0].find(X+"f") is not None and
                    cells[0].find(X+"f").text == "SUM(B2:B4)", "formula lost")


def shapes(doc, root):
    page = doc.getDrawPages().getByIndex(0)
    # Collection must belong to the same remote UNO context; caller sets global ctx.
    collection = remote_ctx.ServiceManager.createInstanceWithContext("com.sun.star.drawing.ShapeCollection", remote_ctx)
    for i in range(2):
        shape = doc.createInstance("com.sun.star.drawing.RectangleShape")
        page.add(shape)
        shape.setPosition(uno.createUnoStruct("com.sun.star.awt.Point", 2000+i*5000, 2000))
        shape.setSize(uno.createUnoStruct("com.sun.star.awt.Size", 3000, 2000))
        shape.String = "SHAPE_"+str(i)
        collection.add(shape)
    group = page.group(collection)
    require(group is not None and group.getCount() == 2, "group missing")
    path = root / "group.pptx"
    save(doc, path, "Impress MS PowerPoint 2007 XML")
    with zipfile.ZipFile(path) as z:
        xml = ET.fromstring(z.read("ppt/slides/slide1.xml"))
    require(any(len(list(g.iter(P+"sp"))) >= 2 for g in xml.iter(P+"grpSp")), "group not exported")


def main():
    global remote_ctx
    cases = [("writer-split", "swriter", split), ("writer-toc", "swriter", toc),
             ("calc-validation-protection", "scalc", validation), ("calc-pivot", "scalc", pivot),
             ("calc-chart-edit", "scalc", chart_edit),
             ("impress-group", "simpress", shapes)]
    failures = []
    with tempfile.TemporaryDirectory(prefix="dung-model-") as tmp:
        root = pathlib.Path(tmp)
        endpoint = "pipe,name=dung_" + uuid.uuid4().hex + ";urp;"
        proc = subprocess.Popen([str(prog/"soffice.exe"), "--headless", "--norestore", "--nologo",
                                 "-env:UserInstallation="+(root/"profile").as_uri(), "--accept="+endpoint])
        desktop = None
        try:
            local = uno.getComponentContext()
            resolver = local.ServiceManager.createInstanceWithContext("com.sun.star.bridge.UnoUrlResolver", local)
            remote_ctx = None
            for _ in range(60):
                try:
                    remote_ctx = resolver.resolve("uno:"+endpoint+"StarOffice.ComponentContext")
                    break
                except Exception:
                    time.sleep(1)
            require(remote_ctx is not None, "UNO connection failed")
            desktop = remote_ctx.ServiceManager.createInstanceWithContext("com.sun.star.frame.Desktop", remote_ctx)
            for name, factory, run in cases:
                doc = None
                try:
                    doc = desktop.loadComponentFromURL("private:factory/"+factory, "_blank", 0, (pv("Hidden", True),))
                    require(doc is not None, "document creation failed")
                    run(doc, root)
                    print("PASS", name, flush=True)
                except Exception as exc:
                    failures.append(name)
                    print("FAIL", name, type(exc).__name__, str(exc), repr(exc), flush=True)
                    traceback.print_exc(file=sys.stdout)
                finally:
                    if doc is not None:
                        try:
                            doc.close(True)
                        except Exception:
                            pass
        finally:
            if desktop is not None:
                try:
                    desktop.terminate()
                except Exception:
                    pass
            try:
                proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait(timeout=10)
    print("STANDALONE UNO ONLY; live LOK NOT RUN; failures:", failures, flush=True)
    return int(bool(failures))


if __name__ == "__main__":
    sys.exit(main())
