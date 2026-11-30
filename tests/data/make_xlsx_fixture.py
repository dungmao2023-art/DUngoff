# SPDX-License-Identifier: MPL-2.0
"""Generate a small genuine XLSX package for direct-import regression."""
import sys
from zipfile import ZipFile, ZIP_DEFLATED

ns = "http://schemas.openxmlformats.org/spreadsheetml/2006/main"
rel = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
pkg = "http://schemas.openxmlformats.org/package/2006/relationships"
book = f'<workbook xmlns="{ns}" xmlns:r="{rel}"><sheets><sheet name="Values" sheetId="1" r:id="rId1"/><sheet name="Formula" sheetId="2" r:id="rId2"/></sheets></workbook>'
relations = f'<Relationships xmlns="{pkg}"><Relationship Id="rId1" Type="{rel}/worksheet" Target="worksheets/sheet1.xml"/><Relationship Id="rId2" Type="{rel}/worksheet" Target="worksheets/sheet2.xml"/></Relationships>'
def sheet(formula=False):
    cells = '<row r="1"><c r="A1" t="inlineStr"><is><t>Kênh</t></is></c><c r="B1" t="inlineStr"><is><t>Doanh thu</t></is></c></row>'
    for row, label, value in [(2,"Online","100.5"),(3,"Online","200"),(4,"Cửa hàng","-25")]:
        number = '<f>1+2</f><v>3</v>' if formula and row == 2 else f'<v>{value}</v>'
        cells += f'<row r="{row}"><c r="A{row}" t="inlineStr"><is><t>{label}</t></is></c><c r="B{row}">{number}</c></row>'
    return f'<worksheet xmlns="{ns}"><sheetData>{cells}</sheetData></worksheet>'
ct = '<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types"><Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/><Default Extension="xml" ContentType="application/xml"/><Override PartName="/xl/workbook.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml"/>'
ct += ''.join(f'<Override PartName="/xl/worksheets/sheet{i}.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml"/>' for i in (1,2)) + '</Types>'
with ZipFile(sys.argv[1], 'w', ZIP_DEFLATED) as z:
    for name, xml in {
        '[Content_Types].xml': ct,
        '_rels/.rels': f'<Relationships xmlns="{pkg}"><Relationship Id="rId1" Type="{rel}/officeDocument" Target="xl/workbook.xml"/></Relationships>',
        'xl/workbook.xml': book,
        'xl/_rels/workbook.xml.rels': relations,
        'xl/worksheets/sheet1.xml': sheet(),
        'xl/worksheets/sheet2.xml': sheet(True),
    }.items():
        z.writestr(name, xml.encode('utf-8'))
