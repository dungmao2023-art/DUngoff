"""Synthetic sparse XLSX; no external dependencies or user data."""
import sys
from zipfile import ZipFile, ZIP_DEFLATED
from pathlib import Path
out = Path(sys.argv[1])
out.parent.mkdir(parents=True, exist_ok=True)
ns = "http://schemas.openxmlformats.org/spreadsheetml/2006/main"
rn = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
pn = "http://schemas.openxmlformats.org/package/2006/relationships"
parts = {
    "xl/workbook.xml": f'<workbook xmlns="{ns}" xmlns:r="{rn}"><sheets><sheet name="Dữ liệu" sheetId="1" r:id="rId1"/><sheet name="Ẩn" sheetId="2" state="hidden" r:id="rId2"/></sheets></workbook>',
    "xl/_rels/workbook.xml.rels": f'<Relationships xmlns="{pn}"><Relationship Id="rId1" Type="{rn}/worksheet" Target="worksheets/sheet2.xml"/><Relationship Id="rId2" Type="{rn}/worksheet" Target="/xl/worksheets/sheet1.xml"/><Relationship Id="rId3" Type="{rn}/sharedStrings" Target="strings.xml"/><Relationship Id="rId4" Type="{rn}/styles" Target="styles.xml"/></Relationships>',
    "xl/styles.xml": f'<styleSheet xmlns="{ns}"><cellXfs count="3"><xf numFmtId="0"/><xf numFmtId="4"/><xf numFmtId="0"/></cellXfs></styleSheet>',
    "xl/strings.xml": f'<sst xmlns="{ns}"><si><r><t>Tiếng </t></r><r><t>Việt</t></r><rPh sb="0" eb="1"><t>ignored</t></rPh></si></sst>',
    "xl/worksheets/sheet2.xml": f'<worksheet xmlns="{ns}"><sheetFormatPr defaultRowHeight="18" defaultColWidth="12"/><cols><col min="1" max="2" width="20"/><col min="3" max="3" hidden="1"/></cols><sheetData><row r="1" ht="24"><c r="A1" t="s"><v>0</v></c><c r="B1" s="2"><f>1+2</f><v>3</v></c><c r="C1" t="inlineStr"><is><t>Xin chào</t></is></c></row><row r="1048576"><c r="XFD1048576"><v>42</v></c></row></sheetData></worksheet>',
    "xl/worksheets/sheet1.xml": f'<worksheet xmlns="{ns}"><sheetData><row r="1"><c r="A1" t="b"><v>1</v></c></row></sheetData></worksheet>',
}
with ZipFile(out, "w", ZIP_DEFLATED) as z:
    for name, xml in parts.items():
        z.writestr(name, xml.encode("utf-8"))
