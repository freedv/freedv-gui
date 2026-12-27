//=========================================================================
// Name:            TciStream.cpp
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

#include <algorithm>
#include <cstring>
#include <limits>

#include "TciStream.h"

namespace
{

// Header fields, as indexes of 32 bit words.
enum HeaderWord
{
    RECEIVER = 0,
    SAMPLE_RATE = 1,
    FORMAT = 2,
    CODEC = 3,
    CRC = 4,
    LENGTH = 5,
    TYPE = 6,
    CHANNELS = 7,
};

}

static uint32_t ReadWord_(std::string const& data, int index)
{
    uint32_t value = 0;
    memcpy(&value, data.data() + index * sizeof(uint32_t), sizeof(value));
    return value;
}

static void WriteWord_(std::string& data, int index, uint32_t value)
{
    memcpy(&data[index * sizeof(uint32_t)], &value, sizeof(value));
}

static size_t BytesPerSample_(uint32_t format)
{
    switch (format)
    {
        case TciStream::INT16: return 2;
        case TciStream::INT24: return 3;
        case TciStream::INT32: return 4;
        case TciStream::FLOAT32: return 4;
        default: return 0;
    }
}

// An integer sample as a float (-1..1).
template<typename T>
static float ToFloat_(T sample)
{
    return (float)(sample / -(double)std::numeric_limits<T>::min());
}

size_t TciStream::frames() const
{
    return channels > 0 ? length / channels : length;
}

bool TciStream::Parse(std::string const& data, TciStream& stream)
{
    if (data.size() < HEADER_SIZE)
    {
        return false;
    }

    stream.receiver = ReadWord_(data, RECEIVER);
    stream.sampleRate = ReadWord_(data, SAMPLE_RATE);
    stream.format = ReadWord_(data, FORMAT);
    stream.length = ReadWord_(data, LENGTH);
    stream.type = ReadWord_(data, TYPE);
    stream.channels = ReadWord_(data, CHANNELS);
    stream.samples.clear();

    // TX_CHRONO frames carry no samples.
    auto bytesPerSample = BytesPerSample_(stream.format);
    if (bytesPerSample == 0)
    {
        return stream.type == TX_CHRONO;
    }

    const char* payload = data.data() + HEADER_SIZE;
    size_t count = std::min<size_t>(stream.length, (data.size() - HEADER_SIZE) / bytesPerSample);
    stream.samples.resize(count);

    for (size_t index = 0; index < count; index++)
    {
        const char* ptr = payload + index * bytesPerSample;
        float value = 0;
        switch (stream.format)
        {
            case INT16:
            {
                int16_t sample = 0;
                memcpy(&sample, ptr, sizeof(sample));
                value = ToFloat_(sample);
                break;
            }
            case INT24:
            {
                // Little endian; read as the top three bytes of 32 bits.
                auto sample = (int32_t)((uint32_t)(uint8_t)ptr[0] << 8 | (uint32_t)(uint8_t)ptr[1] << 16 | (uint32_t)(uint8_t)ptr[2] << 24);
                value = ToFloat_(sample);
                break;
            }
            case INT32:
            {
                int32_t sample = 0;
                memcpy(&sample, ptr, sizeof(sample));
                value = ToFloat_(sample);
                break;
            }
            default:
                memcpy(&value, ptr, sizeof(value));
                break;
        }
        stream.samples[index] = value;
    }
    return true;
}

std::string TciStream::build() const
{
    std::string data(HEADER_SIZE + samples.size() * sizeof(float), '\0');
    WriteWord_(data, RECEIVER, receiver);
    WriteWord_(data, SAMPLE_RATE, sampleRate);
    WriteWord_(data, FORMAT, FLOAT32);
    WriteWord_(data, LENGTH, (uint32_t)samples.size());
    WriteWord_(data, TYPE, type);
    WriteWord_(data, CHANNELS, channels);
    if (!samples.empty())
    {
        memcpy(&data[HEADER_SIZE], samples.data(), samples.size() * sizeof(float));
    }
    return data;
}
