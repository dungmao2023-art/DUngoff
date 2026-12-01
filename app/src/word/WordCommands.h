// SPDX-License-Identifier: MPL-2.0
// Lệnh UNO cho Word (Writer), không phụ thuộc Qt: dùng chung cho ribbon và kiểm thử engine.
// Tên lệnh/đối số được kiểm chứng bằng `dung-smoketest --word` (xem tools/smoketest/word_tests.cpp),
// không suy đoán.
#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace dung::word {

// ---- dựng chuỗi đối số JSON cho postUnoCommand ----
std::string argString(const std::string& name, const std::string& value);
std::string argLong(const std::string& name, long long value);
std::string argFloat(const std::string& name, double value);
std::string argBool(const std::string& name, bool value);
// Gộp nhiều đối số thành một đối tượng JSON: join({argString(...), argLong(...)}).
std::string join(const std::vector<std::string>& args);

// ---- lệnh có đối số: trả về {tên lệnh, JSON đối số} ----
using Call = std::pair<std::string, std::string>;
Call fontName(const std::string& family);
Call fontSize(double points);
Call fontColor(unsigned rgb);       // màu chữ
Call backColor(unsigned rgb);       // tô nền ký tự
Call paragraphStyle(const std::string& styleName);
Call insertTable(int columns, int rows);
// LibreOffice sw/sdi/swriter.sdi: Amount, Horizontal, Proportional.
Call splitCell(int amount, bool horizontal);
// Writer TableRowHeight / TableColumWidth use twips, unlike Calc width commands.
Call tableDimension(bool row, unsigned twips);
// Explicit On=true: never toggle off or delete existing page headers/footers.
Call enablePageBand(bool header, const std::string& pageStyle);
Call insertFootnote(bool endnote);
Call insertImage(const std::string& fileUrl);          // file:///...
// A locked image must fit both dimensions. Work in integer hundredths of
// a centimetre, matching the precision of the resize dialog.
struct ImageSizeRange {int minimum=0,maximum=0;};
inline ImageSizeRange lockedImageRange(double primary,double secondary){
    if(!std::isfinite(primary)||!std::isfinite(secondary)||primary<=0||secondary<=0)return {};
    const double ratio=secondary/primary;
    if(!std::isfinite(ratio)||ratio<0.0001||ratio>10000.)return {};
    const int low=std::max(1,int(std::ceil(1./ratio)));
    const int high=std::min(10000,int(std::floor(10000./ratio)));
    return high>=low?ImageSizeRange{low,high}:ImageSizeRange{};
}
inline bool validLockedImageSize(int oldW,int oldH,int newW,int newH){
    if(oldW<=0||oldH<=0||newW<=0||newH<=0)return false;
    // A 0.01 cm spinbox step is about 5.67 twips; allow only rounding
    // of either dimension, not an arbitrary absolute scale tolerance.
    const double ideal=double(newW)*oldH/oldW;
    const double rounding=3.5*(1.+double(oldH)/oldW);
    return std::abs(newH-ideal)<=rounding;
}
Call hyperlink(const std::string& text, const std::string& url);
Call findNext(const std::string& text, bool backward, bool matchCase = false);
Call replaceAll(const std::string& find, const std::string& replacement, bool matchCase = false);
Call replaceOne(const std::string& find, const std::string& replacement);

// Khối hành chính chèn vào nội dung tài liệu (không phải header/footer lặp).
struct AdminBlock {
    std::string agency, parentAgency, number, placeDate, title, subject, recipient, signerRole, signerName;
};
std::string adminBlockHtml(const AdminBlock& b, bool head, bool tail);

// ---- bảng tra cho giao diện ----
struct StyleChoice { const char* label; const char* styleName; };
const std::vector<StyleChoice>& paragraphStyles();   // Thường, Tiêu đề 1-3
const std::vector<double>& commonFontSizes();

// Danh sách phông từ kết quả getCommandValues(".uno:CharFontName") (JSON của engine).
std::vector<std::string> parseFontList(const std::string& json);

// Đếm từ trong văn bản thường (tách theo khoảng trắng Unicode cơ bản).
int countWords(const std::string& utf8);

}  // namespace dung::word
