//=========================================================================
// Name:            TciStream.h
// Purpose:         The binary frames TCI carries audio in.
//
// Authors:         SQ9FK
// License:
//
//  All rights reserved.
//
//  This program is free software; you can redistribute it and/or modify
//  it under the terms of the GNU General Public License version 2.1,
//  as published by the Free Software Foundation.  This program is
//  distributed in the hope that it will be useful, but WITHOUT ANY
//  WARRANTY; without even the implied warranty of MERCHANTABILITY or
//  FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public
//  License for more details.
//
//  You should have received a copy of the GNU General Public License
//  along with this program; if not, see <http://www.gnu.org/licenses/>.
//
//=========================================================================

#ifndef TCI_STREAM_H
#define TCI_STREAM_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// A TCI stream frame: a 64 byte header (native byte order) followed by
// samples, interleaved if there's more than one channel.
struct TciStream
{
    enum Type : uint32_t
    {
        IQ = 0,
        RX_AUDIO = 1,
        TX_AUDIO = 2,
        TX_CHRONO = 3,
        LINE_OUT = 4,
    };

    enum Format : uint32_t
    {
        INT16 = 0,
        INT24 = 1,
        INT32 = 2,
        FLOAT32 = 3,
    };

    static constexpr size_t HEADER_SIZE = 64;

    uint32_t receiver = 0;
    uint32_t sampleRate = 0;
    uint32_t format = FLOAT32;
    uint32_t type = RX_AUDIO;
    uint32_t channels = 1;

    // The number of samples, counting each channel's: in a TX_CHRONO frame,
    // how many the server wants sent. (Servers differ on whether it counts
    // the samples of every channel or of one, but TCI says every channel's,
    // as most do.)
    uint32_t length = 0;

    // The samples in the frame as floats (-1..1), interleaved.
    std::vector<float> samples;

    // How many samples of each channel the frame has, or asks for.
    size_t frames() const;

    // Reads a frame; false if it isn't one. The samples are those the header
    // says there are, as far as the frame has them.
    static bool Parse(std::string const& data, TciStream& stream);

    // A frame of float32 samples (the header's length and format are set
    // from them).
    std::string build() const;
};

#endif // TCI_STREAM_H
