//==========================================================================
// Name:            defines.h
// Purpose:         Definitions used by plots derived from plot class.
// Created:         August 27, 2012
// Authors:         David Rowe, David Witten
// 
// License:
//
//  This program is free software; you can redistribute it and/or modify
//  it under the terms of the GNU Lesser General Public License version 2.1,
//  as published by the Free Software Foundation.  This program is
//  distributed in the hope that it will be useful, but WITHOUT ANY
//  WARRANTY; without even the implied warranty of MERCHANTABILITY or
//  FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public
//  License for more details.
//
//  You should have received a copy of the GNU Lesser General Public License
//  along with this program; if not, see <http://www.gnu.org/licenses/>.
//
//==========================================================================
#ifndef __FDMDV2_DEFINES__
#define __FDMDV2_DEFINES__

#include <cmath>

#include "wx/wx.h"
#include "logging/ulog.h"
#include "pipeline/modem_stats.h"

#define FDMDV_FCENTRE (1500)        // center of waterfall
#define FDMDV_SCALE \
  825 /* suggested scaling for 16 bit shorts                            */

// Minimum level for the Level gauge, negated.
#define LEVEL_GAUGE_MIN_DB 30

// Level meter LED segments: 10 x 3dB across -30..0dBFS. During TX, green
// up to -9dBFS, amber from -9dBFS, red from -3dBFS (the top segment, which
// is centred on the limiter's -1.5dBFS ceiling). During RX all segments are
// blue: the right radio audio level is low on this scale and is better
// judged from the spectrum display, so TX's zones don't apply.
#define LEVEL_METER_SEGMENT_DB        3.0f
#define LEVEL_METER_AMBER_START_DBFS (-9.0f)
#define LEVEL_METER_RED_START_DBFS   (-3.0f)

// Spectrogram and Waterfall

#define MIN_MAG_DB        -40.0     // min of spectrogram/waterfall magnitude axis
#define MAX_MAG_DB          0.0     // max of spectrogram/waterfall magnitude axis
#define STEP_MAG_DB         5.0     // magnitude axis step
#define BETA                0.95    // constant for time averaging spectrum data
#define MIN_F_HZ            0       // min freq on Waterfall and Spectrum
#define MAX_F_HZ            3000    // max freq on Waterfall and Spectrum
#define STEP_F_HZ           500     // major (e.g. text legend) freq step on Waterfall and Spectrum graticule
#define CENTRE_F_HZ         ((MAX_F_HZ - MIN_F_HZ) / 2.0f) // labelled 0 when Waterfall and Spectrum label from the centre
#define STEP_MINOR_F_HZ     100     // minor (ticks) freq step on Waterfall and Spectrum graticule
#define WATERFALL_SECS_Y    30      // number of seconds represented by y axis of waterfall
#define WATERFALL_SECS_STEP 5       // graticule y axis steps of waterfall
#define DT                  0.10    // time between real time graphing updates
#define FS                  8000    // FDMDV modem sample rate

// Scatter diagram 

#define SCATTER_MEM_SECS    10
// (symbols/frame)/(graphics update period) = symbols/s sent to scatter memory
// memory (symbols) = secs of memory * symbols/sec
#define SCATTER_MEM_SYMS_MAX    ((int)(SCATTER_MEM_SECS*((MODEM_STATS_NC_MAX+1)/DT)))
#define SCATTER_EYE_MEM_ROWS    ((int)(SCATTER_MEM_SECS/DT))

// Waveform plotting constants

#define WAVEFORM_PLOT_FS    400                            // sample rate (points/s) of waveform plotted to screen
#define WAVEFORM_PLOT_TIME  5                              // length or entire waveform on screen
#define WAVEFORM_PLOT_BUF   ((int)(DT*WAVEFORM_PLOT_FS))   // number of new samples we plot per DT

// SNR plot constants
#define NO_SNR_VAL (-10)
#define MAX_SNR_VAL (35)
#define SNR_PLOT_SECONDS (180)
#define SNR_PLOT_SECOND_SEGMENTS (6)
#define SNR_PLOT_DT (0.1)

// "AGC dB" plot: the leveler's applied gain, updated during TX on the TX
// level meter's 25ms tick. EVALUATION AID for the leveler/limiter work --
// not intended to be needed in normal use now that the Level meter shows
// TX level directly, and can be dropped from a final implementation.
// Y range matches the leveler's +/-12dB gain limit.
#define AGC_GAIN_PLOT_SECONDS (10)
#define AGC_GAIN_PLOT_SECOND_SEGMENTS (5)
#define MIN_AGC_GAIN_PLOT_VAL (-12)
#define MAX_AGC_GAIN_PLOT_VAL (12)

// sample rate I/O & conversion constants

#define SAMPLE_RATE         48000                          // 48 kHz sampling rate rec. as we can trust accuracy of sound card
#define N8                  160                            // processing buffer size at 8 kHz
#define MEM8                (FDMDV_OS_TAPS/FDMDV_OS)
#define N48                 (N8*SAMPLE_RATE/FS)            // processing buffer size at 48 kHz
#define NUM_CHANNELS        2                              // I think most sound cards prefer stereo we will convert to mono
#define VOX_TONE_FREQ       1000.0                         // optional left channel vox tone freq
#define VOX_TONE_AMP        30000                          // optional left channel vox tone amp
#define FIFO_SIZE           640                            // default fifo size in ms
#define FRAME_DURATION_MS   20                             // default frame length of 20 mS = 0.02 seconds
#define MS_TO_SEC           1000

// The most microphone audio still waiting to be encoded that's sent once
// transmit starts ending (PTT released, or the voice keyer finished). Normally
// there's far less; more means the microphone's sound card delivered a burst
// (its input FIFO holds up to MAX_INCOMING_AUDIO_SEC), and sending all of it
// would hold PTT, and leave the end-of-over waiting, for as long again.
#define MAX_TX_TAIL_MS      1000
#define RECORD_FILE_SAMPLE_RATE (SAMPLE_RATE)

#define MAX_BITS_PER_CODEC_FRAME 64                            // 1600 bit/s mode
#define MAX_BYTES_PER_CODEC_FRAME (MAX_BITS_PER_CODEC_FRAME/8)
#define MAX_BITS_PER_FDMDV_FRAME 40                            // 2000 bit/s mode

// Squelch
#define SQ_DEFAULT_SNR       -2.0

// Level Gauge
#define FROM_RADIO_MAX       0.8
#define FROM_MIC_MAX         0.8

// RX level meter decay, applied once per GUI update (every DT sec).
// Target: -6 dB/sec.
//   20*log10(LEVEL_BETA) = -6 * DT
//   LEVEL_BETA = 10^(-6*DT/20) = 10^(-0.03) ≈ 0.933   (for DT = 0.10)
// => -0.60 dB per timer fire; the 30 dB meter range fully decays in 5 s.
#define LEVEL_DECAY_DB_PER_SEC 6.0
#define LEVEL_BETA (std::pow(10.0, -LEVEL_DECAY_DB_PER_SEC * DT / 20.0))

// TX level meter: its own 25ms refresh timer, reading raw mic samples from
// the sound card callback (see g_levelMeterTxRawFifo in main.cpp) rather
// than the TX pipeline, whose input arrives in bursts paced by the modem's
// frame size. LEVEL_METER_TX_RAW_BUF_MAX bounds one tick's read and must
// exceed one tick's worth of samples at the highest sound card rate
// (16384 covers 100ms at 96kHz), or the FIFO backs up and drops samples.
#define LEVEL_METER_TX_REFRESH_PERIOD_SEC 0.025
#define LEVEL_METER_TX_REFRESH_TIMER_PERIOD ((int)(LEVEL_METER_TX_REFRESH_PERIOD_SEC*1000))
#define LEVEL_METER_TX_RAW_BUF_MAX 16384

// TX level meter decay: constant dB/sec, matching BBC/IEC 60268-10 Type I
// PPM ballistics (24dB in 2.8s). Attack is instant at this refresh rate.
#define LEVEL_METER_TX_DECAY_DB_PER_SEC 8.7

// TX Attenuation (0.1 dB increments)
#define TX_ATTENUATION_MIN (-300) /* -30 dB */
#define TX_ATTENUATION_MAX (0)
#define TX_ATTENUATION_DEFAULT TX_ATTENUATION_MAX
#define TX_ATTENUATION_SMALL_STEP (2) /* 0.2 dB */
#define TX_ATTENUATION_LARGE_STEP (10) /* 1 dB */

// SNR
#define SNRSLOW_BETA        0.5                           // time constant for slow SNR for display

// Text messaging Data
#define MAX_CALLSIGN         80

// Maximum length (in characters) of the callsign reported over the air
// (e.g. via RADE's reliable text feature) and to FreeDV Reporter/PSK Reporter.
// Valid characters are A-Z, 0-9 and '/'.
#define REPORTING_CALLSIGN_MAX_LENGTH 32

// Real-time memory block size
#define CODEC2_REAL_TIME_MEMORY_SIZE (512*1024)
   
enum
{
    ID_ROTATE_LEFT = wxID_HIGHEST + 1,
    ID_ROTATE_RIGHT,
    ID_RESIZE,
    ID_PAINT_BG
};

// Codec 2 LPC Post Filter defaults, from codec-dev/src/quantise.c

#define CODEC2_LPC_PF_GAMMA 0.5
#define CODEC2_LPC_PF_BETA  0.2

// PlugIns ...

#define PLUGIN_MAX_PARAMS 4

// Locale support - automatically switch to left-to-right rendering if we don't have
// a translation for a RTL language (e.g. Arabic or Hebrew). We don't explicitly
// check for RTL here, just that we have a translation available. No translation 
// means English layout/UI.
//
// Assumption: the system will use a more generic translation if there's no country
// specific one available (example: an 'ar' translation exists but not 'ar_JO').
#define WXWIDGETS_SET_LAYOUT_DIRECTION { \
    bool foundLanguage = false; \
    wxTranslations* translations = wxTranslations::Get(); \
    if (translations != nullptr) { \
        wxString bestLanguage = translations->GetBestTranslation("freedv"); \
        wxArrayString availTranslations = translations->GetAvailableTranslations("freedv"); \
        int rhsUnderscore = bestLanguage.Find('_'); \
        if (rhsUnderscore != wxNOT_FOUND) bestLanguage = bestLanguage.Left(rhsUnderscore); \
        for (size_t i = 0; i < availTranslations.GetCount(); i++) { \
            wxString tmp = availTranslations.Item(i); \
            int lhsUnderscore = tmp.Find('_'); \
            if (lhsUnderscore != wxNOT_FOUND) tmp = tmp.Left(lhsUnderscore); \
            if (tmp == bestLanguage) { \
                foundLanguage = true; \
                break; \
            } \
        } \
    } \
    if (!foundLanguage) { \
        SetLayoutDirection(wxLayout_LeftToRight); \
    } \
}

#endif  //__FDMDV2_DEFINES__
