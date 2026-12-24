#include "qr_matrix.hpp"

#include <exception>
#include <optional>

#include "qrcodegen.hpp"

namespace qris {
namespace {

// Encode `text` at ECC LOW with the smallest fitting version.
// Deliberately NOT QrCode::encodeText(): that forwards to
// encodeSegments() with its default boostEcl=true, which may raise the
// ECC level above LOW when it fits the same version. Size would stay
// the same but the modules (and format bits) would differ from a plain
// LOW symbol; boostEcl=false pins the level to LOW as designed.
std::optional<qrcodegen::QrCode> Encode(const std::string& text) {
    if (text.empty() || text.find('\0') != std::string::npos)
        return std::nullopt;
    try {
        return qrcodegen::QrCode::encodeSegments(
            qrcodegen::QrSegment::makeSegments(text.c_str()),
            qrcodegen::QrCode::Ecc::LOW,
            /*minVersion=*/1, /*maxVersion=*/40, /*mask=*/-1,
            /*boostEcl=*/false);
    } catch (const std::exception&) {
        // data_too_long for payloads beyond version 40 at ECC LOW.
        return std::nullopt;
    }
}

std::string RowString(const qrcodegen::QrCode& qr, int row) {
    std::string out;
    out.reserve(static_cast<size_t>(qr.getSize()));
    for (int x = 0; x < qr.getSize(); ++x)
        out.push_back(qr.getModule(x, row) ? 'I' : ' ');
    return out;
}

} // namespace

int QrMatrixSize(const std::string& text) {
    std::optional<qrcodegen::QrCode> qr = Encode(text);
    return qr ? qr->getSize() : 0;
}

std::string QrMatrixRow(const std::string& text, int row) {
    if (row < 0) return "";
    std::optional<qrcodegen::QrCode> qr = Encode(text);
    if (!qr || row >= qr->getSize()) return "";
    return RowString(*qr, row);
}

std::vector<std::string> QrMatrixRows(const std::string& text) {
    std::optional<qrcodegen::QrCode> qr = Encode(text);
    if (!qr) return {};
    std::vector<std::string> rows;
    rows.reserve(static_cast<size_t>(qr->getSize()));
    for (int y = 0; y < qr->getSize(); ++y) rows.push_back(RowString(*qr, y));
    return rows;
}

} // namespace qris
