# Vendor template collection queue
Official documentation (not downloadable workbook URLs):
- KiotViet hàng hóa: https://www.kiotviet.vn/huong-dan-su-dung-kiotviet/retail-hang-hoa/danh-sach-hang-hoa/
- KiotViet nhập hàng: https://www.kiotviet.vn/huong-dan-su-dung-kiotviet/huong-dan-nhap-hang/tao-phieu-nhap-hang/
- KiotViet nhà cung cấp: https://www.kiotviet.vn/huong-dan-su-dung-kiotviet/huong-dan-nha-cung-cap/xuatnhap-danh-sach-nha-cung-cap-tu-file-excel/
- KiotViet hóa đơn: https://www.kiotviet.vn/huong-dan-su-dung-kiotviet/retail-ban-hang/ban-hang/
- AMIS Kho hàng: https://helpamis.misa.vn/amis-kho-hang/kb/nhap-khau-du-lieu-tu-excel/

The official help pages instruct downloading import files inside the applications. No original XLSX obtained yet. Collect empty workbooks from authorized vendor accounts; verify redistribution permission and actual import in test tenants. Do not commit customer data or fixture workbooks. The generator accepts a local JSON inventory with vendor (misa-amis/misa-sme/kiotviet), version, and entries containing file (relative XLSX path), label, source_url, product_version, distribution_authorized and empty_template_confirmed (both true after human verification). Run python scripts/build-vendor-pack.py inventory.json new-pack.zip. The generator preserves workbook bytes and records SHA256; the tests use synthetic data only, not a compatibility proof.

The library UI now selects the general, MISA AMIS, MISA SME, or KiotViet pack independently. The direct-open path checks the selected workbook's declared source and SHA-256; the user fills the workbook in Excel and saves outside the template folder. Official help links do not represent downloaded files; an empty vendor library must display that no original has been installed.

04/12/2026: user supplied seven KiotViet exported workbooks. Only column headers and employee title/header row retained in schema; transaction and supplier/product data never committed. Installer builds seven blank editable XLSX into its KiotViet pack. Derived exports, not claimed official import workbooks. MISA UI hidden pending real templates; internal pack support retained.

Second user upload adds three distinct detail exports: purchase detail (32 columns), sales return detail (40), customer order detail (51). Supplier schema duplicates the existing 18-column layout. Purchase source had 40 line items grouped into four purchase documents; only headers retained, no records. Total 10 distinct blank XLSX, package version 2026.12.4.2; list and detail remain separate. No verified import compatibility.
