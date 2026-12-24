//==========================================================================
// Name:            freedv_interface.cpp
// Purpose:         Implements a wrapper around the Codec2 FreeDV interface.
// Created:         March 31, 2021
// Authors:         Mooneer Salem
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

#if defined(__clang__)
#if defined(__has_feature) && __has_feature(realtime_sanitizer)
#include <sanitizer/rtsan_interface.h>
#endif // defined(__has_feature) && __has_feature(realtime_sanitizer)
#endif // defined(__clang__)

#include <future>
#include <atomic>
#include <vector>

#include "main.h"
#include "pipeline/RADEReceiveStep.h"
#include "pipeline/RADETransmitStep.h"
#include "pipeline/AudioPipeline.h"
#include "pipeline/BandwidthExpandStep.h"
#include "pipeline/EitherOrStep.h"

#include "util/logging/ulog.h"

using namespace std::placeholders;

#include <wx/string.h>
extern wxString utFreeDVMode;

extern std::atomic<bool> g_bwExpandEnabled;

static const char* GetCurrentModeStrImpl_(FreeDVInterface::RadeVersion version)
{
    return version == FreeDVInterface::RadeVersion::V1 ? "RADEV1" : "RADEV2";
}

FreeDVInterface::FreeDVInterface() :
    textRxFunc_(nullptr),
    modemStatsList_(nullptr),
    rade_(nullptr),
    radeVersion_(RadeVersion::V2),
    speechDec_(nullptr),
    speechEnc_(nullptr),
    radeTxStep_(nullptr),
    sync_(0),
    mistuneState_(0),
    rxFreqOffset_(0.0f),
    radeTextPtr_(nullptr),
    radeTextV1Ptr_(nullptr),
    reliableTextFifo_(RELIABLE_TEXT_FIFO_SIZE + 1)
{
    // The RX statistics block belongs to the interface rather than to a
    // session: the UI reads and writes it from handlers that can land after
    // another thread has stopped the modem. Its FFT is opened with it, so the
    // receive spectrum never meets a closed one between sessions.
    modemStatsList_ = new MODEM_STATS[1]();
    assert(modemStatsList_ != nullptr);
    modem_stats_open(&modemStatsList_[0]);
}

FreeDVInterface::~FreeDVInterface()
{
    if (isRunning()) stop();
    modem_stats_close(&modemStatsList_[0]);
    delete[] modemStatsList_;
}

void FreeDVInterface::OnRadeTextRx_(rade_text_t, const char* txt_ptr, int, void* state) 
{
    log_info("FreeDVInterface::OnRadeTextRx_: received %s", txt_ptr);

    assert(state != nullptr);
    ((FreeDVInterface*)state)->queueReceivedText_(txt_ptr);
}

void FreeDVInterface::OnRadeTextV1Rx_(rade_text_v1_t, const char* txt_ptr, int, void* state)
{
    log_info("FreeDVInterface::OnRadeTextV1Rx_: received %s", txt_ptr);

    assert(state != nullptr);
    ((FreeDVInterface*)state)->queueReceivedText_(txt_ptr);
}

void FreeDVInterface::queueReceivedText_(const char* txt)
{
    char tmpBuf[RELIABLE_TEXT_FIFO_SIZE];
    memset(tmpBuf, 0, RELIABLE_TEXT_FIFO_SIZE);
    strncpy(tmpBuf, txt, RELIABLE_TEXT_FIFO_SIZE - 1);
    reliableTextFifo_.write(tmpBuf, RELIABLE_TEXT_FIFO_SIZE);
}

void FreeDVInterface::setRadeVersion(RadeVersion version)
{
    std::lock_guard<std::mutex> lock(modemLifetimeMutex_);
    if (isRunning())
    {
        log_warn("RADE version can't be changed while running");
        return;
    }
    radeVersion_.store(version, std::memory_order_release);
}

void FreeDVInterface::resetReliableText()
{
    std::unique_lock<std::mutex> lock(reliableTextMutex_);
    receivedReliableText_ = "";
    reliableTextFifo_.reset();
}

const char* FreeDVInterface::getReliableText()
{    
    std::unique_lock<std::mutex> lock(reliableTextMutex_);
    
    if (reliableTextFifo_.numUsed() > 0)
    {
        char tmpBuf[RELIABLE_TEXT_FIFO_SIZE] = { 0 };
        if (reliableTextFifo_.read(tmpBuf, RELIABLE_TEXT_FIFO_SIZE) == 0)
        {
            receivedReliableText_ = tmpBuf;
        }
    }
    
    char* ret = new char[receivedReliableText_.size() + 1];
    assert(ret != nullptr);
    
    if (receivedReliableText_.size() > 0)
    {
        strncpy(ret, receivedReliableText_.c_str(), receivedReliableText_.size());
    }
    ret[receivedReliableText_.size()] = 0;
    return ret;
}

void FreeDVInterface::start(int, bool usingReliableText, bool verbose)
{
    // A callsign can be handed over on another thread while this one is
    // turning the modem off (or on).
    std::lock_guard<std::mutex> lock(modemLifetimeMutex_);

    sync_.store(0, std::memory_order_release);
    // The plots ask for this every tick, so a stop and a start must not carry
    // the last arrow in.
    mistuneState_.store(0, std::memory_order_release);

    // The statistics block is opened once, in the constructor, so clear what
    // the last session left (its SNR, sync and the rest) rather than show it
    // until this session's receive pipeline writes its own. The FFT stays
    // open; the receive pipeline isn't running yet.
    auto fftCfg = modemStatsList_[0].fft_cfg;
    memset(&modemStatsList_[0], 0, sizeof(MODEM_STATS));
    modemStatsList_[0].fft_cfg = fftCfg;

    // Suppress const string warning.
    // TBD - modelFile may be used by RADE in the future!
    char modelFile[1];
    modelFile[0] = 0;
    const bool isV1 = getRadeVersion() == RadeVersion::V1;
    const int radeFlags = RADE_USE_C_ENCODER | RADE_USE_C_DECODER | (isV1 ? 0 : RADE_MODE_V2);
    log_info("Starting %s", getCurrentModeStr());
    rade_.store(rade_open(modelFile, radeFlags | (verbose ? 0 : RADE_VERBOSE_0)));
    assert(rade_.load() != nullptr);

    // rade_tx()/rade_rx() are the first code paths to actually read every byte of
    // RADE's large statically-compiled neural net weight tables -- rade_open() above
    // only points internal structs at that memory, it doesn't touch it. On a loaded
    // machine those pages can still need to be faulted in from scratch, which has been
    // observed to stall the real-time TX/RX thread by hundreds of ms on its very
    // first live frame after PTT.
    //
    // Run the dummy inference on a throwaway instance, NOT rade_ itself: rade_rx()'s
    // sync detector keeps IIR-smoothed state (Ry_smooth, frame_sync_odd/even, etc.)
    // inside struct rade that rade_open() zeroes but a live call does not -- feeding
    // it one warmup frame nudges that state off its pristine zeroed start and was
    // confirmed via CI to cause intermittent loss of sync during real acquisition.
    // The weight tables a throwaway instance touches are the same static, read-only
    // memory the real rade_ instance reads, so paging them in this way still avoids
    // the first-frame stall without perturbing any state rade_ will actually use.
    //
    // shortcut: what's paged in here is only what rade_tx() and a rade_rx() that
    // hasn't found sync read. rade_rx_v2.c runs update_frame_sync_decode() (the
    // decoder and sync nets) only from its RADE_RX_V2_SYNC branch, which a warmup
    // frame from a fresh instance never reaches, so the first frame that acquires
    // sync can still stall; drive the throwaway instance to sync if that shows up.
    {
        struct rade* warmupRade = rade_open(modelFile, radeFlags | RADE_VERBOSE_0);
        if (warmupRade != nullptr)
        {
            std::vector<float> warmupFeatures(rade_n_features_in_out(warmupRade), 0.0f);
            std::vector<RADE_COMP> warmupTxOut(rade_n_tx_out(warmupRade));
            rade_tx(warmupRade, warmupTxOut.data(), warmupFeatures.data());

            std::vector<RADE_COMP> warmupRxIn(rade_nin_max(warmupRade));
            std::vector<float> warmupRxFeatures(rade_n_features_in_out(warmupRade), 0.0f);
            std::vector<float> warmupEooBits(rade_n_eoo_bits(warmupRade) + 1, 0.0f); // (0 bits for V2)
            int warmupHasEoo = 0;
            rade_rx(warmupRade, warmupRxFeatures.data(), &warmupHasEoo, warmupEooBits.data(), warmupRxIn.data());

            rade_close(warmupRade);
        }
    }

    if (usingReliableText)
    {
        log_info("creating RADE text object");
        if (isV1)
        {
            radeTextV1Ptr_ = rade_text_v1_create();
            assert(radeTextV1Ptr_ != nullptr);

            rade_text_v1_set_rx_callback(radeTextV1Ptr_, &FreeDVInterface::OnRadeTextV1Rx_, this);
            rade_text_v1_enable_stats_output(radeTextV1Ptr_, utFreeDVMode != "");
        }
        else
        {
            radeTextPtr_ = rade_text_create();
            assert(radeTextPtr_ != nullptr);

            rade_text_set_rx_callback(radeTextPtr_, &FreeDVInterface::OnRadeTextRx_, this);

            if (utFreeDVMode != "")
            {
                rade_text_enable_stats_output(radeTextPtr_, true);
            }
        }
    }

    speechDec_ = rade_speech_dec_open();
    assert(speechDec_ != nullptr);

    speechEnc_ = rade_speech_enc_open();
    assert(speechEnc_ != nullptr);
}

void FreeDVInterface::stop()
{
    std::lock_guard<std::mutex> lock(modemLifetimeMutex_);

    // Reachable twice on a shutdown race between a Stop click's
    // "TurningOff" thread and OnExit() (both serialize on stoppingMutex;
    // this function is also idempotent as a backstop so the second call
    // is a no-op instead of closing handles that are already gone).
    
    if (radeTextPtr_ != nullptr)
    {
        rade_text_destroy(radeTextPtr_);
        radeTextPtr_ = nullptr;
    }
    if (radeTextV1Ptr_ != nullptr)
    {
        rade_text_v1_destroy(radeTextV1Ptr_);
        radeTextV1Ptr_ = nullptr;
    }
    
    // Clear rade_ before closing so isRunning() is false (and the getters
    // see nullptr) before the handle goes away.
    auto rade = rade_.exchange(nullptr);
    if (rade != nullptr)
    {
        rade_close(rade);
    }

    rade_speech_enc_close(speechEnc_); // accepts nullptr
    speechEnc_ = nullptr;
    rade_speech_dec_close(speechDec_);
    speechDec_ = nullptr;
    radeTxStep_ = nullptr;
}

int FreeDVInterface::getTotalBits()
{
    // Special case for RADE.
    return 1;
}

int FreeDVInterface::getTotalBitErrors()
{
    // Special case for RADE.
    return 0;
}

float FreeDVInterface::getVariance() const
{
    // Special case for RADE.
    return 0.0;
}

const char* FreeDVInterface::getCurrentModeStr() const
{
    return GetCurrentModeStrImpl_(getRadeVersion());
}

const char* FreeDVInterface::getCurrentTxModeStr() const
{
    return GetCurrentModeStrImpl_(getRadeVersion());
}

int FreeDVInterface::getSync() const
{
    return sync_.load(std::memory_order_acquire);
}

MistuneState FreeDVInterface::getMistuneState() const
{
    switch (mistuneState_.load(std::memory_order_acquire))
    {
        case -1: return MistuneState::TOO_LOW;
        case 1: return MistuneState::TOO_HIGH;
        default: return MistuneState::UNKNOWN;
    }
}

int FreeDVInterface::getTxModemSampleRate() const FREEDV_NONBLOCKING
{
    return RADE_MODEM_SAMPLE_RATE;
}

int FreeDVInterface::getTxSpeechSampleRate() const
{
    return RADE_SPEECH_SAMPLE_RATE;
}

int FreeDVInterface::getTxNumSpeechSamples() const
{
    // Asked from the UI while another thread may be stopping the modem, which
    // releases rade_; there's no frame to size until it's back.
    auto rade = rade_.load();
    return rade == nullptr ? 0 : rade_n_features_in_out(rade) * RADE_SPEECH_FRAME_SAMPLES / RADE_SPEECH_NB_FEATURES;
}

int FreeDVInterface::getTxNNomModemSamples() const FREEDV_NONBLOCKING
{
    // The transmit step's figure is the modem's own plus the silence that
    // follows the end of over, so ask the modem: the transmit pipeline it
    // would otherwise reach through radeTxStep_ is owned by the TX thread,
    // which frees it when the session ends while this is called from others.
    auto rade = rade_.load();
    if (rade == nullptr) return 0;

    // Verified that rade_api.c from librade has no unbounded operations
    // as of 2025-10-03.
    FREEDV_BEGIN_VERIFIED_SAFE
    return std::max(rade_n_tx_out(rade), RADETransmitStep::EooLengthInSamples(rade));
    FREEDV_END_VERIFIED_SAFE
}

int FreeDVInterface::getRxModemSampleRate() const
{
    return RADE_MODEM_SAMPLE_RATE;
}

int FreeDVInterface::getRxNumModemSamples() const
{
    auto rade = rade_.load();
    return rade == nullptr ? 0 : rade_nin_max(rade);
}

int FreeDVInterface::getRxNumSpeechSamples() const FREEDV_NONBLOCKING
{
    auto rade = rade_.load();
    return rade == nullptr ? 0 : rade_n_features_in_out(rade) * RADE_SPEECH_FRAME_SAMPLES / RADE_SPEECH_NB_FEATURES;
}

int FreeDVInterface::getRxSpeechSampleRate() const FREEDV_NONBLOCKING
{
    return RADE_SPEECH_SAMPLE_RATE;
}

void FreeDVInterface::setReliableText(const char* callsign)
{
    // stop() on another thread releases the handles used here.
    std::lock_guard<std::mutex> lock(modemLifetimeMutex_);

    auto rade = rade_.load();
    if (rade != nullptr && radeTextPtr_ != nullptr)
    {
        log_info("generating RADE text string");
        rade_text_generate_tx_string(radeTextPtr_, callsign, strlen(callsign));
    }
    else if (rade != nullptr && radeTextV1Ptr_ != nullptr)
    {
        // (V1 only has room for the first 8 characters.)
        log_info("generating RADE V1 text symbols");
        std::vector<float> eooBits(rade_n_eoo_bits(rade));
        rade_text_v1_generate_tx_string(radeTextV1Ptr_, callsign, strlen(callsign), eooBits.data(), eooBits.size());
        rade_tx_set_eoo_bits(rade, eooBits.data());
    }
}

float FreeDVInterface::getSNREstimate()
{
    return (getSync() ? radeSnr_.load(std::memory_order_acquire) : 0);
}

float FreeDVInterface::getCurrentRxModemOffset()
{
    // Read from the GUI thread, so use the copy the RX thread publishes
    // rather than reading the modem state it's updating.
    return rxFreqOffset_.load(std::memory_order_acquire);
}

IPipelineStep* FreeDVInterface::createTransmitPipeline(
    int inputSampleRate, 
    int outputSampleRate) 
{
    // Special handling for RADE. Note that ParallelStep is not being used
    // as it has known issues with Bluetooth and macOS (but only with RADE;
    // analog and legacy modes appear to function properly).
    radeTxStep_ = new RADETransmitStep(rade_.load(), speechEnc_, radeTextPtr_);

    // An 8 kHz mic gives RADE nothing above 4 kHz to encode; have the
    // backend fill in that part of the features instead.
    radeTxStep_->setNarrowbandInput(inputSampleRate <= 8000);
        
    auto pipeline = new AudioPipeline(inputSampleRate, outputSampleRate);
    pipeline->appendPipelineStep(radeTxStep_);
    return pipeline;
}

IPipelineStep* FreeDVInterface::createReceivePipeline(
    int inputSampleRate, int outputSampleRate,
    realtime_fp<std::atomic<int>*()> const& getRxStateFn,
    realtime_fp<float()> const& getFreqOffsetFn,
    realtime_fp<float*()> const& getSigPwrAvgFn)
{
    std::shared_ptr<ReceivePipelineState> state = std::make_shared<ReceivePipelineState>();
    assert(state != nullptr);

    state->getRxStateFn = getRxStateFn;
    state->getFreqOffsetFn = getFreqOffsetFn;
    state->getSigPwrAvgFn = getSigPwrAvgFn;
   
    auto rxStep = new RADEReceiveStep(rade_.load(), speechDec_, radeTextPtr_, +[](RADEReceiveStep* step) FREEDV_NONBLOCKING {
        FreeDVInterface* state = (FreeDVInterface*)step->getStateObj();
        auto finalSync = step->getSync();
        (*step->getRxStateFn()()).store(finalSync, std::memory_order_release);
        state->sync_.store(finalSync, std::memory_order_release);
        state->radeSnr_.store(step->getSnr(), std::memory_order_release);
        state->mistuneState_.store(step->getMistuneState(), std::memory_order_release);

        // Verified that rade_freq_offset() is a simple getter as of 2026-10-22.
        FREEDV_BEGIN_VERIFIED_SAFE
        state->rxFreqOffset_.store(rade_freq_offset(state->rade_.load()), std::memory_order_release);
        FREEDV_END_VERIFIED_SAFE
    }, getFreqOffsetFn, radeTextV1Ptr_);
    rxStep->setStateObj(this);
    rxStep->setRxStateFn(getRxStateFn);

    auto pipeline = new AudioPipeline(inputSampleRate, outputSampleRate);
    pipeline->appendPipelineStep(rxStep);
     
    auto bwExpandStep = new BandwidthExpandStep();
    auto bwExpandBypass = new AudioPipeline(bwExpandStep->getInputSampleRate(), bwExpandStep->getOutputSampleRate());
        
    auto eitherOrBwExpandStep = new EitherOrStep(
        +[]() FREEDV_NONBLOCKING { return g_bwExpandEnabled.load(std::memory_order_acquire); },
        bwExpandStep,
        bwExpandBypass
    );
    pipeline->appendPipelineStep(eitherOrBwExpandStep);

    return pipeline;
}

void FreeDVInterface::restartTxVocoder() FREEDV_NONBLOCKING
{ 
    // The step belongs to the TX thread's pipeline, which takes it with it
    // when the session ends; there's nothing left to restart then.
    if (radeTxStep_ != nullptr)
    {
        radeTxStep_->restartVocoder(); 
    }
}
