// SPDX-License-Identifier: MPL-2.0
#include "ZipLite.h"
#include <QFile>
#include <QObject>
#include <array>
#include <limits>
#include <utility>
#include "miniz.h"

namespace ft {

quint32 zipCrc32(const QByteArray& data)
{
    static const auto table=[]{
        std::array<quint32,256> values{};
        for (quint32 n = 0; n < 256; ++n) {
            quint32 c = n;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            values[n] = c;
        }
        return values;
    }();
    quint32 c = 0xFFFFFFFFu;
    for (char ch : data) c = table[(c ^ quint8(ch)) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

// Raw DEFLATE, using the vendored MIT-licensed miniz decoder.
// The archive's declared output size is only a bound, never trusted as
// evidence of a successful decode. No auto-growing allocation is used.
bool inflateRaw(const QByteArray& in, qint64 expectedSize, qint64 maxSize, QByteArray* out, QString* err)
{
    if(!out) return false;
    out->clear();
    auto bad=[&](const QString& message){if(err)*err=message;return false;};
    if(expectedSize<0||expectedSize>maxSize||expectedSize>=std::numeric_limits<qsizetype>::max())
        return bad(QObject::tr("kích thước giải nén %1 vượt giới hạn %2").arg(expectedSize).arg(maxSize));
    if(in.isEmpty())return bad(QObject::tr("dữ liệu nén bị cụt"));
    // One sentinel byte lets the decoder read the end-of-block marker even
    // when the legitimate output exactly fills the buffer (including empty).
    QByteArray decoded;
    decoded.resize(qsizetype(expectedSize)+1);
    tinfl_decompressor decoder;
    tinfl_init(&decoder);
    size_t consumed=size_t(in.size()),produced=size_t(decoded.size());
    auto* dest=reinterpret_cast<mz_uint8*>(decoded.data());
    const auto status=tinfl_decompress(&decoder,reinterpret_cast<const mz_uint8*>(in.constData()),
        &consumed,dest,dest,&produced,TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    if(status!=TINFL_STATUS_DONE||produced!=size_t(expectedSize)||consumed!=size_t(in.size()))
        return bad(QObject::tr("dữ liệu DEFLATE hỏng, dư hoặc sai kích thước khai báo"));
    decoded.resize(qsizetype(expectedSize));
    *out=std::move(decoded);
    return true;
}

// ---------------- ZIP ----------------
static quint32 u32(const QByteArray& b, int o) { return quint32(quint8(b[o])) | (quint32(quint8(b[o + 1])) << 8) | (quint32(quint8(b[o + 2])) << 16) | (quint32(quint8(b[o + 3])) << 24); }
static quint16 u16(const QByteArray& b, int o) { return quint16(quint8(b[o]) | (quint8(b[o + 1]) << 8)); }

bool ZipReader::open(const QString& path, QString* err)
{
    m_entries.clear();m_entryIndex.clear();
    m_path = path;
    auto bad = [&](const QString& m) { if (err) *err = m; m_entries.clear();m_entryIndex.clear();m_path.clear(); return false; };
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return bad(QObject::tr("không mở được tệp: %1").arg(f.errorString()));
    const qint64 size = f.size();
    if (size < 22) return bad(QObject::tr("không phải tệp ZIP (quá nhỏ)"));
    const qint64 tailLen = qMin<qint64>(size, 22 + 65535);
    if(!f.seek(size-tailLen))return bad(QObject::tr("Không đọc được cuối tệp ZIP"));
    const QByteArray tail = f.read(tailLen);
    if(tail.size()!=tailLen)return bad(QObject::tr("Cuối tệp ZIP bị cụt"));
    int eocd = -1;
    for(int i=int(tail.size())-22;i>=0;--i){
        if(u32(tail,i)!=0x06054b50u||i+22+u16(tail,i+20)!=tail.size())continue;
        const auto candidateSize=u32(tail,i+12),candidateOffset=u32(tail,i+16);
        const auto candidateCount=u16(tail,i+10);
        // EOCD magic can also occur in a legal archive comment. A normal
        // central directory must end exactly at its own EOCD, not earlier.
        // Preserve the explicit ZIP64 rejection for genuine sentinel fields.
        if(candidateSize!=0xFFFFFFFFu&&candidateOffset!=0xFFFFFFFFu&&candidateCount!=0xFFFF&&
           (qint64(candidateOffset)+candidateSize!=size-tailLen+i||
            quint64(candidateCount)*46>candidateSize))continue;
        if(eocd>=0)return bad(QObject::tr("ZIP có nhiều vị trí kết thúc mơ hồ"));
        eocd=i;
    }
    if (eocd < 0) return bad(QObject::tr("không phải tệp ZIP hợp lệ (không thấy bảng thư mục trung tâm)"));
    const quint16 total = u16(tail, eocd + 10);
    if(u16(tail,eocd+4)!=0||u16(tail,eocd+6)!=0||u16(tail,eocd+8)!=total)
        return bad(QObject::tr("ZIP nhiều đĩa chưa được hỗ trợ"));
    const quint32 cdSize = u32(tail, eocd + 12), cdOff = u32(tail, eocd + 16);
    if (total == 0xFFFF || cdSize == 0xFFFFFFFFu || cdOff == 0xFFFFFFFFu) return bad(QObject::tr("ZIP64 chưa được hỗ trợ"));
    if (qint64(cdOff)+cdSize>size-tailLen+eocd||cdSize>32u*1024*1024||quint64(total)*46>cdSize)
        return bad(QObject::tr("bảng thư mục ZIP hỏng"));
    if(!f.seek(cdOff))return bad(QObject::tr("Vị trí bảng thư mục ZIP sai"));
    const QByteArray cd = f.read(cdSize);
    if (cd.size() != int(cdSize)) return bad(QObject::tr("không đọc đủ bảng thư mục ZIP"));
    int p = 0;
    m_entries.reserve(total);m_entryIndex.reserve(total);
    for (int i = 0; i < total; ++i) {
        if (p + 46 > cd.size() || u32(cd, p) != 0x02014b50u) return bad(QObject::tr("mục thư mục ZIP hỏng"));
        ZipEntryInfo e;
        const quint16 flags = u16(cd, p + 8);
        e.method = u16(cd, p + 10);
        e.crc = u32(cd, p + 16);
        e.csize = u32(cd, p + 20);
        e.usize = u32(cd, p + 24);
        const int nlen = u16(cd, p + 28), elen = u16(cd, p + 30), clen = u16(cd, p + 32);
        e.localOffset = u32(cd, p + 42);
        e.encrypted = (flags & 1) != 0;
        e.zip64 = e.csize == 0xFFFFFFFFu || e.usize == 0xFFFFFFFFu || e.localOffset == 0xFFFFFFFFu;
        if (p + 46 + nlen + elen + clen > cd.size()) return bad(QObject::tr("mục thư mục ZIP bị cụt"));
        e.name = QString::fromUtf8(cd.constData() + p + 46, nlen);
        // Preserve first-match semantics for general ZIP callers. OOXML
        // readers separately reject duplicate package entries.
        if(!m_entryIndex.contains(e.name))m_entryIndex.insert(e.name,m_entries.size());
        m_entries.push_back(e);
        p += 46 + nlen + elen + clen;
    }
    if(p!=cd.size())return bad(QObject::tr("Bảng thư mục ZIP có dữ liệu dư chưa hỗ trợ"));
    if(err)err->clear();return true;
}

const ZipEntryInfo* ZipReader::find(const QString& name) const
{
    const auto it=m_entryIndex.constFind(name);
    return it==m_entryIndex.cend()?nullptr:&m_entries.at(it.value());
}

bool ZipReader::read(const ZipEntryInfo& e, QByteArray* out, QString* err, qint64 maxSize) const
{
    if(!out){if(err)*err=QObject::tr("Thiếu bộ đệm ZIP");return false;}
    auto bad = [&](const QString& m) { if (err) *err = m; out->clear(); return false; };
    if(maxSize<0)return bad(QObject::tr("Giới hạn ZIP không hợp lệ"));
    if (e.encrypted) return bad(QObject::tr("'%1' được mã hoá").arg(e.name));
    if (e.zip64) return bad(QObject::tr("'%1' dùng ZIP64 (chưa hỗ trợ)").arg(e.name));
    if (e.usize > quint64(maxSize)) return bad(QObject::tr("'%1' quá lớn (%2 byte)").arg(e.name).arg(e.usize));
    // Bound the input allocation too; an attacker can declare a tiny output
    // but a huge compressed stream. Normal incompressible data needs only
    // small DEFLATE overhead (allow up to 1 MiB or 1% of the caller limit).
    const quint64 overhead=qMax(quint64(1024*1024),quint64(maxSize)/100);
    if(e.csize>quint64(maxSize)+overhead)return bad(QObject::tr("Dữ liệu nén quá lớn"));
    if(e.method!=0&&e.method!=8)return bad(QObject::tr("'%1' dùng phương pháp nén %2 chưa hỗ trợ").arg(e.name).arg(e.method));
    if(e.method==0&&e.csize!=e.usize)return bad(QObject::tr("'%1': kích thước không khớp").arg(e.name));
    QFile f(m_path);
    if (!f.open(QIODevice::ReadOnly)) return bad(QObject::tr("không mở được tệp: %1").arg(f.errorString()));
    if (!f.seek(qint64(e.localOffset))) return bad(QObject::tr("vị trí mục sai"));
    const QByteArray lh = f.read(30);
    if (lh.size() != 30 || u32(lh, 0) != 0x04034b50u) return bad(QObject::tr("tiêu đề cục bộ của '%1' hỏng").arg(e.name));
    const quint16 localFlags=u16(lh,6);
    if((localFlags&1)||u16(lh,8)!=e.method)return bad(QObject::tr("Tiêu đề ZIP không khớp phương thức nén hoặc mã hoá"));
    const quint16 nameLength=u16(lh,26);
    const qint64 dataOff=qint64(e.localOffset)+30+nameLength+u16(lh,28);
    if (dataOff + qint64(e.csize) > f.size()) return bad(QObject::tr("dữ liệu của '%1' vượt quá tệp").arg(e.name));
    const auto localName=f.read(nameLength);
    if(localName.size()!=nameLength||QString::fromUtf8(localName)!=e.name)
        return bad(QObject::tr("Tên mục ZIP không khớp thư mục trung tâm"));
    // A data descriptor (bit 3) may legitimately defer CRC and sizes.
    if(!(localFlags&8)&&(u32(lh,14)!=e.crc||u32(lh,18)!=e.csize||u32(lh,22)!=e.usize))
        return bad(QObject::tr("CRC hoặc kích thước ZIP không khớp tiêu đề"));
    if(!f.seek(dataOff))return bad(QObject::tr("Vị trí dữ liệu ZIP sai"));
    const QByteArray raw = f.read(qint64(e.csize));
    if (raw.size() != qint64(e.csize)) return bad(QObject::tr("không đọc đủ dữ liệu '%1'").arg(e.name));
    if (e.method == 0) {
        if (e.csize != e.usize) return bad(QObject::tr("'%1': kích thước không khớp").arg(e.name));
        *out = raw;
    } else if (e.method == 8) {
        QString ie;
        if (!inflateRaw(raw, qint64(e.usize), maxSize, out, &ie)) return bad(QObject::tr("'%1': %2").arg(e.name, ie));
    } else return bad(QObject::tr("'%1' dùng phương pháp nén %2 chưa hỗ trợ").arg(e.name).arg(e.method));
    if (zipCrc32(*out) != e.crc) return bad(QObject::tr("'%1': sai CRC32 (tệp có thể hỏng)").arg(e.name));
    if(err)err->clear();return true;
}

} // namespace ft
