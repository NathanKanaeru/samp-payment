// QR module matrix for a text payload (typically a QRIS qr_string),
// exposed row by row so Pawn scripts can render the code themselves
// (e.g. as textdraws) without an external QR image.
//
// Encoding is fixed: error correction level LOW, smallest version that
// fits, no ECC boosting. LOW keeps the symbol as small (fewest modules)
// as possible, which matters when every module costs a textdraw; the
// trade-off is the least damage tolerance, acceptable for a code shown
// on screen and scanned directly. Segment mode follows the payload:
// numeric / alphanumeric when the whole text fits those charsets (the
// usual EMV QRIS payload is alphanumeric), byte mode otherwise.
//
// The matrix has NO quiet zone: row strings are exactly QrMatrixSize()
// characters, 'I' for a dark module and ' ' (space) for a light one.
// Renderers must add their own quiet zone (4 modules of light margin)
// around the symbol or scanners may refuse to read it.
//
// All functions are pure and host-testable; caching for repeated native
// calls lives in main.cpp.
#pragma once

#include <string>
#include <vector>

namespace qris {

// Modules per side of the QR symbol for `text` (21, 25, 29, ...), or 0
// when the text cannot be encoded: empty, contains a NUL byte, or too
// long for the largest QR version at ECC level LOW.
int QrMatrixSize(const std::string& text);

// One row of the matrix: QrMatrixSize() characters, 'I' = dark module,
// ' ' = light module, no quiet zone. Returns "" when the text cannot be
// encoded (see QrMatrixSize) or `row` is outside [0, size).
std::string QrMatrixRow(const std::string& text, int row);

// Whole matrix, one string per row (see QrMatrixRow). Empty vector when
// the text cannot be encoded. Lets callers that need every row encode
// once instead of once per row.
std::vector<std::string> QrMatrixRows(const std::string& text);

} // namespace qris
