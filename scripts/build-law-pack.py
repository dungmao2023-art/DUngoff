#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Fetch original official legal PDFs, retain provenance; no claim of current legal effect."""
import argparse,csv,hashlib,json,time
from html.parser import HTMLParser
from pathlib import Path
from urllib.parse import urljoin,urlparse
from urllib.request import Request,urlopen,HTTPRedirectHandler,build_opener

# Confirmed official publication pages. No general internet crawling or
# guessed file URLs. Original documents are not necessarily consolidated.
SOURCES=[
 ("Lao_dong","45-2019-QH14_Bo_luat_Lao_dong","https://vanban.chinhphu.vn/?docid=198540&lang=vi&pageid=27160",["45.signed.pdf"]),
 ("Bao_hiem","41-2024-QH15_Luat_Bao_hiem_xa_hoi","https://vanban.chinhphu.vn/?classid=1&docid=211199&pageid=27160&typegroupid=3",["41-2024-qh15.pdf"]),
 ("Ke_toan","88-2015-QH13_Luat_Ke_toan","https://vanban.chinhphu.vn/default.aspx?docid=183198&lang=vi&pageid=27160",["88.signed.pdf"]),
 ("Van_thu","30-2020-ND-CP_Cong_tac_van_thu","https://vanban.chinhphu.vn/?docid=199378&pageid=27160",["30.signed.pdf"]),
 ("Doanh_nghiep","59-2020-QH14_Luat_Doanh_nghiep","https://vanban.chinhphu.vn/?docid=200447&pageid=27160",["59.signed.pdf","59tiep.pdf"]),
 ("Thue","108-2025-QH15_Luat_Quan_ly_thue","https://vanban.chinhphu.vn/?docid=216541&orggroupid=1&pageid=27160",["108-qh15.signed.pdf"]),
 ("Thue","109-2025-QH15_Luat_Thue_thu_nhap_ca_nhan","https://vanban.chinhphu.vn/?docid=216495&pageid=27160",["luat109-2025.pdf"]),
 ("Hoa_don_chung_tu","254-2026-ND-CP_Hoa_don_dien_tu","https://vanban.chinhphu.vn/?docid=218689&pageid=27160&typegroupid=4",["254-ndcp.signed.pdf"]),
 ("Hoa_don_chung_tu","91-2026-TT-BTC_Hoa_don_chung_tu_dien_tu","https://vanban.chinhphu.vn/?docid=219006&pageid=27160",["91-btc.signed.pdf"]),
]
HOSTS={"vanban.chinhphu.vn","datafiles.chinhphu.vn"}
def allowed(url):
    p=urlparse(url)
    return p.scheme=="https" and p.hostname in HOSTS and not p.username and not p.password
class Redirect(HTTPRedirectHandler):
    def redirect_request(self,req,fp,code,msg,headers,newurl):
        if not allowed(newurl): raise ValueError("unsafe redirect")
        return super().redirect_request(req,fp,code,msg,headers,newurl)
opener=build_opener(Redirect())
def get(url,limit):
    if not allowed(url): raise ValueError("unapproved source")
    with opener.open(Request(url,headers={"User-Agent":"DungOffice-content-pack/1.0"}),timeout=45) as r:
        if not allowed(r.geturl()): raise ValueError("unapproved final source")
        b=r.read(limit+1)
        if len(b)>limit: raise ValueError("download exceeds limit")
        return b
class Links(HTMLParser):
    def __init__(self): super().__init__(convert_charrefs=True);self.links=[]
    def handle_starttag(self,tag,attrs):
        if tag=="a":
            href=dict(attrs).get("href")
            if href:self.links.append(href)
def build(root):
    root.mkdir(parents=True,exist_ok=False)
    cat=root/"00_HUONG_DAN_VA_DANH_MUC";cat.mkdir()
    rows=[];provenance=[]
    for group,title,page,names in SOURCES:
        parser=Links();parser.feed(get(page,4*1024*1024).decode("utf-8"))
        links=[urljoin(page,href) for href in parser.links]
        for n,filename in enumerate(names,1):
            matches={u for u in links if allowed(u) and urlparse(u).hostname=="datafiles.chinhphu.vn" and urlparse(u).path.rsplit("/",1)[-1].lower()==filename.lower()}
            if len(matches)!=1: raise ValueError("official attachment missing or ambiguous: "+filename)
            url=matches.pop();data=get(url,32*1024*1024)
            if not data.startswith(b"%PDF-") or b"%%EOF" not in data[-4096:]: raise ValueError("not a complete PDF")
            rel=f"{group}/{title}"+(f"_phan{n}" if len(names)>1 else "")+".pdf"
            dest=root/rel;dest.parent.mkdir(exist_ok=True);dest.write_bytes(data)
            rows.append([rel,"Bản ban hành gốc; kiểm tra sửa đổi và hiệu lực","Cổng TTĐT Chính phủ",page,"PDF"])
            provenance.append({"path":rel,"page":page,"download":url,"sha256":hashlib.sha256(data).hexdigest(),"bytes":len(data)})
            print("Downloaded",rel,len(data),flush=True);time.sleep(1)
    (root/"manifest.json").write_text(json.dumps({"id":"kho-luat","name":"Kho luật – bản ban hành gốc","version":"2026.12.4.1"},ensure_ascii=False),encoding="utf-8")
    (root/"provenance.json").write_text(json.dumps(provenance,ensure_ascii=False,indent=2),encoding="utf-8")
    with (cat/"DANH_MUC_TAP_TIN.csv").open("w",encoding="utf-8-sig",newline="") as f:
        w=csv.writer(f);w.writerow(["Duong_dan","Tinh_trang","Nguon_goc","URL","Dinh_dang"]);w.writerows(rows)
    with (cat/"NGUON_THAM_KHAO_CHINH_THUC.csv").open("w",encoding="utf-8-sig",newline="") as f:
        w=csv.writer(f);w.writerow(["Nhom","Van_ban_nguon","URL","Huong_dan"])
        for group,title,page,_ in SOURCES:w.writerow([group,title,page,"Kiểm tra văn bản hợp nhất, sửa đổi, hiệu lực trên vbpl.vn"])
if __name__=="__main__":
    p=argparse.ArgumentParser();p.add_argument("root",type=Path);build(p.parse_args().root)
