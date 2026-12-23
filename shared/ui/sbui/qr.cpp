#include "sbui/qr.hpp"
#include "sb/gfx.hpp"

#include "qrcodegen.h"

#include <string>

int sbui::draw_qr(std::string_view text, int x, int y, int maxSide)
{
    // qrcodegen wants a C string.
    const std::string input{text};
    uint8_t code[qrcodegen_BUFFER_LEN_MAX];
    uint8_t temp[qrcodegen_BUFFER_LEN_MAX];
    if (!qrcodegen_encodeText(input.c_str(), temp, code, qrcodegen_Ecc_MEDIUM, qrcodegen_VERSION_MIN, qrcodegen_VERSION_MAX, qrcodegen_Mask_AUTO, true))
    {
        return 0;
    }

    constexpr int QUIET = 4;
    constexpr sb::gfx::Color WHITE{0xFFFFFFFFu};
    constexpr sb::gfx::Color BLACK{0x000000FFu};

    const int size       = qrcodegen_getSize(code);
    const int moduleSize = maxSide / (size + 2 * QUIET);
    if (moduleSize < 1) { return 0; }
    sb::gfx::fill(x, y, (size + 2 * QUIET) * moduleSize, (size + 2 * QUIET) * moduleSize, WHITE);
    for (int row = 0; row < size; ++row)
    {
        for (int column = 0; column < size; ++column)
        {
            if (!qrcodegen_getModule(code, column, row)) { continue; }
            sb::gfx::fill(x + (column + QUIET) * moduleSize, y + (row + QUIET) * moduleSize, moduleSize, moduleSize, BLACK);
        }
    }
    return (size + 2 * QUIET) * moduleSize;
}
