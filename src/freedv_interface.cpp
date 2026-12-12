//==========================================================================
// Name:            freedv_interface.cpp
// Purpose:         Implements a wrapper around the Codec2 FreeDV interface.
// Created:         March 31, 2021
// Authors:         Mooneer Salem
// 
// License:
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
//==========================================================================

#if defined(__clang__)
#if defined(__has_feature) && __has_feature(realtime_sanitizer)
#include <sanitizer/rtsan_interface.h>
#endif // defined(__has_feature) && __has_feature(realtime_sanitizer)
#endif // defined(__clang__)

#include <future>
#include <atomic>

#include "main.h"
#include "codec2_fdmdv.h"
#include "lpcnet.h"
#include "pipeline/ParallelStep.h"
#include "pipeline/FreeDVTransmitStep.h"
#include "pipeline/FreeDVReceiveStep.h"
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

static const char* GetCurrentModeStrImpl_(int mode)
{
    switch(mode)
    {
        case FREEDV_MODE_700D:
            return "700D";
        case FREEDV_MODE_700E:
            return "700E";
        case FREEDV_MODE_1600:
            return "1600";
        case FREEDV_MODE_RADE:
            return "RADEV1";
        default:
            return "unk";
    }
}

FreeDVInterface::FreeDVInterface() :
    textRxFunc_(nullptr),
    singleRxThread_(false),
    txMode_(0),
    rxMode_(0),
    squelchEnabled_(false),
    modemStatsList_(nullptr),
    modemStatsIndex_(0),
    currentTxMode_(nullptr),
    currentRxMode_(nullptr),
    lastSyncRxMode_(nullptr),
    rade_(nullptr),
    lpcnetEncState_(nullptr),
    radeTxStep_(nullptr),
    sync_(0),
    rxFreqOffset_(0.0f),
    radeTextPtr_(nullptr),
    reliableTextFifo_(RELIABLE_TEXT_FIFO_SIZE + 1)
{
    // One block to begin with, so the getters have something valid to name
    // before the first session; start() replaces them if it needs more.
    modemStatsList_ = new MODEM_STATS[1]();
    assert(modemStatsList_ != nullptr);
    modem_stats_open(&modemStatsList_[0]);
    modemStatsListSize_ = 1;
}

FreeDVInterface::~FreeDVInterface()
{
    if (isRunning()) stop();
    for (int index = 0; index < modemStatsListSize_; index++)
    {
        modem_stats_close(&modemStatsList_[index]);
    }
    delete[] modemStatsList_;
}


static void callback_err_fn(void *fifo, short error_pattern[], int sz_error_pattern)
{
    codec2_fifo_write((struct FIFO*)fifo, error_pattern, sz_error_pattern);
}

void FreeDVInterface::OnReliableTextRx_(reliable_text_t rt, const char* txt_ptr, int, void* state) 
{
    log_info("FreeDVInterface::OnReliableTextRx_: received %s", txt_ptr);
    
    FreeDVInterface* obj = (FreeDVInterface*)state;
    assert(obj != nullptr);
    
    char tmpBuf[RELIABLE_TEXT_FIFO_SIZE];
    memset(tmpBuf, 0, RELIABLE_TEXT_FIFO_SIZE);
    strncpy(tmpBuf, txt_ptr, RELIABLE_TEXT_FIFO_SIZE - 1);
    obj->reliableTextFifo_.write(tmpBuf, RELIABLE_TEXT_FIFO_SIZE);

    reliable_text_reset(rt);
}

void FreeDVInterface::OnRadeTextRx_(rade_text_t, const char* txt_ptr, int, void* state) 
{
    log_info("FreeDVInterface::OnRadeTextRx_: received %s", txt_ptr);
    
    FreeDVInterface* obj = (FreeDVInterface*)state;
    assert(obj != nullptr);
    
    char tmpBuf[RELIABLE_TEXT_FIFO_SIZE];
    memset(tmpBuf, 0, RELIABLE_TEXT_FIFO_SIZE);
    strncpy(tmpBuf, txt_ptr, RELIABLE_TEXT_FIFO_SIZE - 1);
    obj->reliableTextFifo_.write(tmpBuf, RELIABLE_TEXT_FIFO_SIZE);
}

float FreeDVInterface::GetMinimumSNR_(int mode)
{
    switch(mode)
    {
        case FREEDV_MODE_700D:
            return -2.0f;
        case FREEDV_MODE_700E:
            return 1.0f;
        case FREEDV_MODE_1600:
            return 4.0f;
        default:
            return 0.0f;
    }
}

void FreeDVInterface::start(int txMode, int, bool singleRxThread, bool usingReliableText, bool verbose)
{
    // A callsign can be handed over on another thread while this one is
    // turning the modem off (or on).
    std::lock_guard<std::mutex> lock(modemLifetimeMutex_);

    sync_.store(0, std::memory_order_release);
    rxFreqOffset_.store(0.0f, std::memory_order_release);
    singleRxThread_ = enabledModes_.size() > 1 ? singleRxThread : true;

    if (!enabledModes_.empty() && modemStatsListSize_ != (int)enabledModes_.size())
    {
        for (int index = 0; index < modemStatsListSize_; index++)
        {
            modem_stats_close(&modemStatsList_[index]);
        }
        delete[] modemStatsList_;
        modemStatsList_ = new MODEM_STATS[enabledModes_.size()]();
        assert(modemStatsList_ != nullptr);
        for (int index = 0; index < (int)enabledModes_.size(); index++)
        {
            modem_stats_open(&modemStatsList_[index]);
        }
        modemStatsListSize_ = (int)enabledModes_.size();
    }
    else
    {
        // Kept from the last session, so clear what it left: not every mode
        // writes every field (1600 never sets sync_metric), and the Stats box
        // would otherwise show the previous mode's value all session. The FFT
        // stays open; the receive pipeline isn't running yet.
        for (int index = 0; index < modemStatsListSize_; index++)
        {
            auto fftCfg = modemStatsList_[index].fft_cfg;
            memset(&modemStatsList_[index], 0, sizeof(MODEM_STATS));
            modemStatsList_[index].fft_cfg = fftCfg;
        }
    }
    
    float minimumSnr = 999.0f;
    for (auto& mode : enabledModes_)
    {
        if (mode >= FREEDV_MODE_RADE)
        {
            // Special case for RADE.
            // Note: multi-RX not currently supported.
            rxMode_.store(mode, std::memory_order_release);
            txMode_.store(mode, std::memory_order_release);
            modemStatsIndex_.store(0, std::memory_order_release);

            // Suppress const string warning.
            // TBD - modelFile may be used by RADE in the future!
            char modelFile[1];
            modelFile[0] = 0;
            rade_ = rade_open(modelFile, RADE_USE_C_ENCODER | RADE_USE_C_DECODER | (verbose ? 0 : RADE_VERBOSE_0));
            assert(rade_ != nullptr);

            // rade_tx()/rade_rx() are the first code paths to actually read every byte of
            // RADE's large statically-compiled neural net weight tables -- rade_open() above
            // only points internal structs at that memory, it doesn't touch it. On a loaded
            // machine those pages can still need to be faulted in from scratch, which has been
            // observed to stall the real-time TX/RX thread by hundreds of ms on its very first
            // live frame (right after PTT, or right after initial sync).
            //
            // Run the dummy inference on a throwaway instance, NOT rade_ itself: rade_rx()'s
            // sync detector keeps IIR-smoothed state (Ry_smooth, frame_sync_odd/even, etc.)
            // inside struct rade that rade_open() zeroes but a live call does not -- feeding
            // it one warmup frame nudges that state off its pristine zeroed start and was
            // confirmed via CI to cause intermittent loss of sync during real acquisition.
            // The weight tables a throwaway instance touches are the same static, read-only
            // memory the real rade_ instance reads, so paging them in this way still avoids
            // the first-frame stall without perturbing any state rade_ will actually use.
            {
                struct rade* warmupRade = rade_open(modelFile, RADE_USE_C_ENCODER | RADE_USE_C_DECODER | RADE_VERBOSE_0);
                if (warmupRade != nullptr)
                {
                    std::vector<float> warmupFeatures(rade_n_features_in_out(warmupRade), 0.0f);
                    std::vector<RADE_COMP> warmupTxOut(rade_n_tx_out(warmupRade));
                    rade_tx(warmupRade, warmupTxOut.data(), warmupFeatures.data());
        
                    std::vector<RADE_COMP> warmupRxIn(rade_nin_max(warmupRade));
                    std::vector<float> warmupRxFeatures(rade_n_features_in_out(warmupRade), 0.0f);
                    int warmupHasEoo = 0;
                    rade_rx(warmupRade, warmupRxFeatures.data(), &warmupHasEoo, nullptr, warmupRxIn.data());
        
                    rade_close(warmupRade);
                }
            }

            if (usingReliableText)
            {
                log_info("creating RADE text object");
                radeTextPtr_ = rade_text_create();
                assert(radeTextPtr_ != nullptr);

                rade_text_set_rx_callback(radeTextPtr_, &FreeDVInterface::OnRadeTextRx_, this);

                if (utFreeDVMode != "")
                {
                    rade_text_enable_stats_output(radeTextPtr_, true);
                }
            }

            float zeros[320] = {0};
            float in_features[5*NB_TOTAL_FEATURES] = {0};
            fargan_init(&fargan_);
            fargan_cont(&fargan_, zeros, in_features);

            lpcnetEncState_ = lpcnet_encoder_create();
            assert(lpcnetEncState_ != nullptr);
            
            continue;
        }

        struct freedv* dv = freedv_open(mode);
        assert(dv != nullptr);
        
        snrVals_.push_back(-20);
        
        dvObjects_.push_back(dv);
        
        float tempSnr = GetMinimumSNR_(mode);
        if (tempSnr < minimumSnr)
        {
            minimumSnr = tempSnr;
        }
        snrAdjust_.push_back(tempSnr);
        squelchVals_.push_back(0.0f);
        
        FreeDVTextFnState* fnStateObj = new FreeDVTextFnState;
        fnStateObj->interfaceObj = this;
        fnStateObj->modeObj = dv;
        textFnObjs_.push_back(fnStateObj);
            
        struct FIFO* errFifo = codec2_fifo_create(2*freedv_get_sz_error_pattern(dv) + 1);
        assert(errFifo != nullptr);
        
        errorFifos_.push_back(errFifo);
        
        freedv_set_callback_error_pattern(dv, &callback_err_fn, errFifo);
        
        if (mode == txMode)
        {
            currentTxMode_.store(dv, std::memory_order_release);
            currentRxMode_.store(dv, std::memory_order_release);
            rxMode_.store(mode, std::memory_order_release);
            txMode_.store(mode, std::memory_order_release);
        }
        
        if (usingReliableText)
        {
            reliable_text_t rt = reliable_text_create();
            assert(rt != nullptr);
            
            reliable_text_use_with_freedv(rt, dv, &FreeDVInterface::OnReliableTextRx_, this);
            reliableText_.push_back(rt);
        }
    }
    
    // Loop back through SNR adjust list and subtract minimum from each entry.
    for (size_t index = 0; index < snrAdjust_.size(); index++)
    {
        snrAdjust_[index] -= minimumSnr;
    }
}

void FreeDVInterface::stop()
{
    std::lock_guard<std::mutex> lock(modemLifetimeMutex_);

    snrAdjust_.clear();
    squelchVals_.clear();
    snrVals_.clear();
    
    for (auto& fnState : textFnObjs_)
    {
        delete fnState;
    }
    textFnObjs_.clear();
    
    for (auto& reliableTextObj : reliableText_)
    {
        reliable_text_destroy(reliableTextObj);
    }
    reliableText_.clear();

    if (radeTextPtr_ != nullptr)
    {
        rade_text_destroy(radeTextPtr_);
        radeTextPtr_ = nullptr;
    }
    
    for (auto& dv : dvObjects_)
    {
        freedv_close(dv);
    }
    dvObjects_.clear();
    
    for (auto& fifo : errorFifos_)
    {
        codec2_fifo_destroy(fifo);
    }
    errorFifos_.clear();
        
    enabledModes_.clear();
    
    currentTxMode_.store(nullptr, std::memory_order_release);
    currentRxMode_.store(nullptr, std::memory_order_release);
    modemStatsIndex_.store(0, std::memory_order_relaxed);
    txMode_.store(0, std::memory_order_relaxed);
    rxMode_.store(0, std::memory_order_release);

    if (rade_ != nullptr)
    {
        rade_close(rade_);
    }
    rade_ = nullptr;

    if (lpcnetEncState_ != nullptr)
    {
        lpcnet_encoder_destroy(lpcnetEncState_);
    }
    lpcnetEncState_ = nullptr;
    radeTxStep_ = nullptr;
}

void FreeDVInterface::setRunTimeOptions(bool clip, bool bpf)
{
    for (auto& dv : dvObjects_)
    {
        freedv_set_clip(dv, clip);   // 700D/700E
        freedv_set_tx_bpf(dv, bpf);  // 700D/700E
    }
}

bool FreeDVInterface::usingTestFrames() const
{
    bool result = false;
    for (auto& dv : dvObjects_)
    {
        result |= freedv_get_test_frames(dv);
    }
    return result;
}

void FreeDVInterface::resetTestFrameStats()
{
    for (auto& dv : dvObjects_)
    {
        freedv_set_test_frames(dv, 1);
    }
    resetBitStats();
}

void FreeDVInterface::resetBitStats()
{
    for (auto& dv : dvObjects_)
    {
        freedv_set_total_bits(dv, 0);
        freedv_set_total_bit_errors(dv, 0);
    }
}

void FreeDVInterface::setTestFrames(bool testFrames, bool combine)
{
    for (auto& dv : dvObjects_)
    {
        freedv_set_test_frames(dv, testFrames);
        freedv_set_test_frames_diversity(dv, combine);
    }
}

int FreeDVInterface::getTotalBits()
{
    auto tmpMode = currentRxMode_.load(std::memory_order_acquire);
    
    // Special case for RADE.
    if (tmpMode == nullptr) return 1;

    return freedv_get_total_bits(tmpMode);
}

int FreeDVInterface::getTotalBitErrors()
{
    auto tmpMode = currentRxMode_.load(std::memory_order_acquire);
     
    // Special case for RADE.
    if (tmpMode == nullptr) return 0;

    return freedv_get_total_bit_errors(tmpMode);
}

float FreeDVInterface::getVariance() const
{
    auto tmpMode = currentRxMode_.load(std::memory_order_acquire);
    
    // Special case for RADE.
    if (tmpMode == nullptr) return 0.0;

    struct CODEC2 *c2 = freedv_get_codec2(tmpMode);
    if (c2 != NULL)
        return codec2_get_var(c2);
    else
        return 0.0;
}

int FreeDVInterface::getErrorPattern(short** outputPattern)
{
    auto tmpMode = currentRxMode_.load(std::memory_order_acquire);
    
    // Special case for RADE.
    if (tmpMode == nullptr) return 0;

    int size = freedv_get_sz_error_pattern(tmpMode);
    if (size > 0)
    {
        *outputPattern = new short[size];
        int index = 0;
        for (auto& dv : dvObjects_)
        {
            if (dv == currentRxMode_)
            {
                struct FIFO* currentErrFifo = errorFifos_[index];
                if (codec2_fifo_read(currentErrFifo, *outputPattern, size) == 0)
                {
                    return size;
                }
            }
            index++;
        }
        
        delete[] *outputPattern;
        *outputPattern = nullptr;
    }
    
    return 0;
}

const char* FreeDVInterface::getCurrentModeStr() const
{
    return GetCurrentModeStrImpl_(rxMode_);
}

const char* FreeDVInterface::getCurrentTxModeStr() const
{
    return GetCurrentModeStrImpl_(txMode_.load(std::memory_order_acquire));
}

void FreeDVInterface::changeTxMode(int txMode)
{
    if (txMode >= FREEDV_MODE_RADE)
    {
        txMode_.store(txMode, std::memory_order_release);
        return;
    }

    int index = 0;
    for (auto& mode : enabledModes_)
    {
        if (mode == txMode)
        {
            currentTxMode_.store(dvObjects_[index], std::memory_order_release);
            txMode_.store(mode, std::memory_order_release);
            return;
        }
        index++;
    }
    
    // Cannot change to mode we're not already listening for.
    assert(false);
}

void FreeDVInterface::setSync(int val) FREEDV_NONBLOCKING
{
    auto tmpMode = currentRxMode_.load(std::memory_order_acquire);
    
    // Special case for RADE.
    if (tmpMode == nullptr) return;

    for (auto& dv : dvObjects_)
    {
        // TBD: do it only for 700*.
        freedv_set_sync(dv, val);
    }
}

int FreeDVInterface::getSync() const
{
    return sync_.load(std::memory_order_acquire);
}

void FreeDVInterface::setEq(int val)
{
    for (auto& dv : dvObjects_)
    {
        freedv_set_eq(dv, val);
    }
}

void FreeDVInterface::setCarrierAmplitude(int c, float amp)
{
    for (auto& dv : dvObjects_)
    {
        freedv_set_carrier_ampl(dv, c, amp);
    }
}

void FreeDVInterface::setVerbose(bool val)
{
    for (auto& dv : dvObjects_)
    {
        freedv_set_verbose(dv, val ? 2 : 0);
    }
}

void FreeDVInterface::FreeDVTextRxFn_(void *callback_state, char c)
{
    FreeDVTextFnState* fnState = (FreeDVTextFnState*)callback_state;
    if (fnState->modeObj == fnState->interfaceObj->currentRxMode_.load(std::memory_order_acquire))
    {
        // Only forward text onto RX function if this is the currently sync'd mode.
        fnState->interfaceObj->textRxFunc_(callback_state, c);
    }
}

void FreeDVInterface::setTextCallbackFn(void (*rxFunc)(void *, char), char (*txFunc)(void *))
{
    textRxFunc_ = rxFunc;
    
    int index = 0;
    for (auto& dv : dvObjects_)
    {
        freedv_set_callback_txt(dv, &FreeDVTextRxFn_, txFunc, textFnObjs_[index++]);
    }
}

int FreeDVInterface::getTxModemSampleRate() const FREEDV_NONBLOCKING
{
    if (txMode_.load(std::memory_order_acquire) >= FREEDV_MODE_RADE)
    {
        return RADE_MODEM_SAMPLE_RATE;
    }

    auto txDv = currentTxMode_.load(std::memory_order_acquire);
    assert(txDv != nullptr);
    return freedv_get_modem_sample_rate(txDv);
}

int FreeDVInterface::getTxSpeechSampleRate() const
{
    if (txMode_.load(std::memory_order_acquire) >= FREEDV_MODE_RADE)
    {
        return RADE_SPEECH_SAMPLE_RATE;
    }

    auto txDv = currentTxMode_.load(std::memory_order_acquire);
    assert(txDv != nullptr);
    return freedv_get_speech_sample_rate(txDv);
}

int FreeDVInterface::getTxNumSpeechSamples() const
{
    if (txMode_.load(std::memory_order_acquire) >= FREEDV_MODE_RADE)
    {
        // Asked from the UI while another thread may be ending the session,
        // which releases rade_; there's no frame to size until it's back.
        auto rade = rade_;
        return rade == nullptr ? 0 : rade_n_features_in_out(rade) * LPCNET_FRAME_SIZE / NB_TOTAL_FEATURES;
    }

    auto txDv = currentTxMode_.load(std::memory_order_acquire);
    assert(txDv != nullptr);
    return freedv_get_n_speech_samples(txDv);   
}

int FreeDVInterface::getTxNNomModemSamples() const FREEDV_NONBLOCKING
{
    if (txMode_.load(std::memory_order_acquire) >= FREEDV_MODE_RADE)
    {
        // stop() releases rade_ while other threads still ask for the frame
        // size; there's no session to size until it's back.
        auto rade = rade_;
        if (rade == nullptr) return 0;

        // Verified that rade_api.c from librade has no unbounded operations
        // as of 2025-10-03.
        FREEDV_BEGIN_VERIFIED_SAFE
        return std::max(rade_n_tx_out(rade), radeTxStep_ != nullptr ? radeTxStep_->eooLengthInSamples() : rade_n_tx_eoo_out(rade));
        FREEDV_END_VERIFIED_SAFE
    }

    auto txDv = currentTxMode_.load(std::memory_order_acquire);
    assert(txDv != nullptr);
    return freedv_get_n_nom_modem_samples(txDv);   
}

void FreeDVInterface::setLpcPostFilter(int enable, int bassBoost, float beta, float gamma)
{
    for (auto& dv : dvObjects_)
    {
        struct CODEC2 *c2 = freedv_get_codec2(dv);
        if (c2 != NULL) 
        {
            codec2_set_lpc_post_filter(c2, enable, bassBoost, beta, gamma);
        }
    }
}

void FreeDVInterface::setTextVaricodeNum(int num)
{
    for (auto& dv : dvObjects_)
    {
        freedv_set_varicode_code_num(dv, num);
    }
}

int FreeDVInterface::getRxModemSampleRate() const
{
    if (rxMode_.load(std::memory_order_acquire) >= FREEDV_MODE_RADE)
    {
        return RADE_MODEM_SAMPLE_RATE;
    }

    int result = 0;
    for (auto& dv : dvObjects_)
    {
        int tmp = freedv_get_modem_sample_rate(dv);
        if (tmp > result) result = tmp;
    }
    return result;
}

int FreeDVInterface::getRxNumModemSamples() const
{
    if (rxMode_.load(std::memory_order_acquire) >= FREEDV_MODE_RADE)
    {
        auto rade = rade_;
        return rade == nullptr ? 0 : rade_nin_max(rade);
    }

    int result = 0;
    for (auto& dv : dvObjects_)
    {
        int tmp = freedv_get_n_max_modem_samples(dv);
        if (tmp > result) result = tmp;
    }
    return result;
}

int FreeDVInterface::getRxNumSpeechSamples() const FREEDV_NONBLOCKING
{
    if (rxMode_.load(std::memory_order_acquire) >= FREEDV_MODE_RADE)
    {
        auto rade = rade_;
        return rade == nullptr ? 0 : rade_n_features_in_out(rade) * LPCNET_FRAME_SIZE / NB_TOTAL_FEATURES;
    }

    int result = 0;
    for (auto& dv : dvObjects_)
    {
        int tmp = freedv_get_n_speech_samples(dv);
        if (tmp > result) result = tmp;
    }
    return result;
}

int FreeDVInterface::getRxSpeechSampleRate() const FREEDV_NONBLOCKING
{
    if (rxMode_.load(std::memory_order_acquire) >= FREEDV_MODE_RADE)
    {
        return RADE_SPEECH_SAMPLE_RATE;
    }

    int result = 0;
    for (auto& dv : dvObjects_)
    {
        int tmp = freedv_get_speech_sample_rate(dv);
        if (tmp > result) result = tmp;
    }
    return result;
}

void FreeDVInterface::setSquelch(bool enable, float level) FREEDV_NONBLOCKING
{
    int index = 0;
    
    squelchEnabled_ = enable;
    
    for (auto& dv : dvObjects_)
    {
        freedv_set_squelch_en(dv, enable);
        squelchVals_[index] = level + snrAdjust_[index];
        freedv_set_snr_squelch_thresh(dv, squelchVals_[index++]);
    }
}

void FreeDVInterface::resetReliableText()
{
    // stop() on another thread destroys the objects used here.
    std::lock_guard<std::mutex> lock(modemLifetimeMutex_);

    for (auto& rt : reliableText_)
    {
        reliable_text_reset(rt);
    }
    
    {
        std::unique_lock<std::mutex> lock(reliableTextMutex_);
        receivedReliableText_ = "";
        reliableTextFifo_.reset();
    }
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

void FreeDVInterface::setReliableText(const char* callsign)
{
    // stop() on another thread releases the handles used here.
    std::lock_guard<std::mutex> lock(modemLifetimeMutex_);

    // Special case for RADE.
    if (rade_ != nullptr && radeTextPtr_ != nullptr)
    {
        log_info("generating RADE text string");
        int nsyms = rade_n_eoo_bits(rade_);
        float* eooSyms = new float[nsyms];
        assert(eooSyms);

        rade_text_generate_tx_string(radeTextPtr_, callsign, strlen(callsign), eooSyms, nsyms);
        rade_tx_set_eoo_bits(rade_, eooSyms);

        delete[] eooSyms;
    }

    for (auto& rt : reliableText_)
    {
        reliable_text_set_string(rt, callsign, strlen(callsign));
    }
}

float FreeDVInterface::getSNREstimate()
{
    if (txMode_.load(std::memory_order_acquire) >= FREEDV_MODE_RADE)
    {
        // Special handling for RADE
        return (getSync() ? radeSnr_.load(std::memory_order_acquire) : 0);
    }
    else
    {
        return getCurrentRxModemStats()->snr_est;
    }
}

float FreeDVInterface::getCurrentRxModemOffset()
{
    // Read from the GUI thread, so use the copy the RX thread publishes
    // rather than reading the modem state it's updating.
    return rxFreqOffset_.load(std::memory_order_acquire);
}

IPipelineStep* FreeDVInterface::createTransmitPipeline(
    int inputSampleRate, 
    int outputSampleRate, 
    realtime_fp<float()> const& getFreqOffsetFn,
    std::shared_ptr<IRealtimeHelper> realtimeHelper)
{
    std::vector<IPipelineStep*> parallelSteps;

    if (txMode_.load(std::memory_order_acquire) >= FREEDV_MODE_RADE)
    {
        // Special handling for RADE. Note that ParallelStep is not being used
        // as it has known issues with Bluetooth and macOS (but only with RADE;
        // analog and legacy modes appear to function properly).
        radeTxStep_ = new RADETransmitStep(rade_, lpcnetEncState_);
        
        auto pipeline = new AudioPipeline(inputSampleRate, outputSampleRate);
        pipeline->appendPipelineStep(radeTxStep_);
        return pipeline;
    }

    parallelSteps.reserve(dvObjects_.size()); 
    for (auto& dv : dvObjects_)
    {
        parallelSteps.push_back(new FreeDVTransmitStep(dv, getFreqOffsetFn));
    }
    
    realtime_fp<int(ParallelStep*)> modeFn = 
        +[](ParallelStep* s) FREEDV_NONBLOCKING {
            FreeDVInterface* thisObj = (FreeDVInterface*)s->getCallbackState();
            int index = 0;

            auto currentTxMode = thisObj->currentTxMode_.load(std::memory_order_acquire);
            auto txModeInt = thisObj->txMode_.load(std::memory_order_acquire);

            // Special handling for RADE.
            if (txModeInt >= FREEDV_MODE_RADE) return 0;

            for (auto& dv : thisObj->dvObjects_)
            {
                if (dv == currentTxMode) return index;
                index++;
            }
            return -1;
        };
        
    auto parallelStep = new ParallelStep(
        inputSampleRate,
        outputSampleRate,
        false,
        modeFn,
        modeFn,
        parallelSteps,
        nullptr,
        this,
        std::move(realtimeHelper)
    );
    
    return parallelStep;
}

IPipelineStep* FreeDVInterface::createReceivePipeline(
    int inputSampleRate, int outputSampleRate,
    realtime_fp<std::atomic<int>*()> const& getRxStateFn,
    realtime_fp<int()> const& getChannelNoiseFn,
    realtime_fp<int()> const& getChannelNoiseSnrFn,
    realtime_fp<float()> const& getFreqOffsetFn,
    realtime_fp<float*()> const& getSigPwrAvgFn,
    std::shared_ptr<IRealtimeHelper> realtimeHelper)
{
    std::vector<IPipelineStep*> parallelSteps;

    std::shared_ptr<ReceivePipelineState> state = std::make_shared<ReceivePipelineState>();
    assert(state != nullptr);

    state->getRxStateFn = getRxStateFn;
    state->getChannelNoiseFn = getChannelNoiseFn;
    state->getChannelNoiseSnrFn = getChannelNoiseSnrFn;
    state->getFreqOffsetFn = getFreqOffsetFn;
    state->getSigPwrAvgFn = getSigPwrAvgFn;
   
    if (txMode_ >= FREEDV_MODE_RADE)
    {
        // special handling for RADE
        auto rxStep = new RADEReceiveStep(rade_, &fargan_, radeTextPtr_, +[](RADEReceiveStep* step) FREEDV_NONBLOCKING {
            FreeDVInterface* state = (FreeDVInterface*)step->getStateObj();
            auto finalSync = step->getSync();
            (*step->getRxStateFn()()).store(finalSync, std::memory_order_release);
            state->sync_.store(finalSync, std::memory_order_release);
            state->radeSnr_.store(step->getSnr(), std::memory_order_release);

            // Verified that rade_freq_offset() is a simple getter as of 2026-10-22.
            FREEDV_BEGIN_VERIFIED_SAFE
            state->rxFreqOffset_.store(rade_freq_offset(state->rade_), std::memory_order_release);
            FREEDV_END_VERIFIED_SAFE
            }, getFreqOffsetFn);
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
    else
    { 
        for (auto& dv : dvObjects_)
        {
            auto recvStep = new FreeDVReceiveStep(dv);
            assert(recvStep != nullptr);
        
            parallelSteps.push_back(recvStep);
        }

        state->preProcessFn = +[](ParallelStep* s) FREEDV_NONBLOCKING {
            FreeDVInterface* thisObj = (FreeDVInterface*)s->getCallbackState();
            return thisObj->preProcessRxFn_(s);
        };
        state->postProcessFn = +[](ParallelStep* s) FREEDV_NONBLOCKING {
            FreeDVInterface* thisObj = (FreeDVInterface*)s->getCallbackState();
            return thisObj->postProcessRxFn_(s);
        };
    } 
        
    auto parallelStep = new ParallelStep(
        inputSampleRate,
        outputSampleRate,
        !singleRxThread_ && parallelSteps.size() > 1,
        state->preProcessFn,
        state->postProcessFn,
        parallelSteps,
        state,
        this,
        std::move(realtimeHelper)
    );
    
    return parallelStep;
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

int FreeDVInterface::preProcessRxFn_(ParallelStep* stepObj) FREEDV_NONBLOCKING
{
    int rxIndex = 0;
    ReceivePipelineState* state = static_cast<ReceivePipelineState*>(stepObj->getState());

    if (txMode_ >= FREEDV_MODE_RADE)
    {
        // special handling for RADE
        return 0;
    }

    // Set initial state for each step prior to execution.
    auto& parallelSteps = stepObj->getParallelSteps();
    for (auto& step : parallelSteps)
    {
        assert(step != nullptr);
        
        FreeDVReceiveStep* castedStep = (FreeDVReceiveStep*)step;
        castedStep->setSigPwrAvg(*state->getSigPwrAvgFn());
        castedStep->setChannelNoiseEnable(state->getChannelNoiseFn(), state->getChannelNoiseSnrFn());
        castedStep->setFreqOffset(state->getFreqOffsetFn());
    }
    
    // If the current RX mode is still sync'd, only process through that one.
    auto tmpMode = currentRxMode_.load(std::memory_order_acquire);
    for (auto& dv : dvObjects_)
    {
        FreeDVReceiveStep* castedStep = (FreeDVReceiveStep*)parallelSteps[rxIndex];
        if (dv == tmpMode && castedStep->getSync())
        {
            return rxIndex;
        }
        rxIndex++;
    }
    
    return -1;
};

int FreeDVInterface::postProcessRxFn_(ParallelStep* stepObj) FREEDV_NONBLOCKING
{
    ReceivePipelineState* state = static_cast<ReceivePipelineState*>(stepObj->getState());
    auto& parallelSteps = stepObj->getParallelSteps();
    auto tmpMode = currentRxMode_.load(std::memory_order_acquire);

    // If the current RX mode is still sync'd, only let that one out.
    int rxIndex = 0;
    int indexWithSync = 0;
    int maxSyncFound = -25;
    struct freedv* dvWithSync = nullptr;

    if (dvObjects_.size() == 0 || txMode_ >= FREEDV_MODE_RADE) goto skipSyncCheck;

    for (auto& dv : dvObjects_)
    {
        FreeDVReceiveStep* castedStep = (FreeDVReceiveStep*)parallelSteps[rxIndex];
        if (dv == tmpMode && castedStep->getSync())
        {
            dvWithSync = dv;
            indexWithSync = rxIndex;
            goto skipSyncCheck;
        }
        rxIndex++;
    }
    
    // Otherwise, find the mode that's sync'd and has the highest SNR.
    rxIndex = 0;
    for (auto& dv : dvObjects_)
    {
        struct MODEM_STATS *tmpStats = &modemStatsList_[rxIndex];
        freedv_get_modem_extended_stats(dv, tmpStats);
    
        if (!(isnan(tmpStats->snr_est) || isinf(tmpStats->snr_est))) {
            snrVals_[rxIndex] = 0.95*snrVals_[rxIndex] + (1.0 - 0.95)*tmpStats->snr_est;
        }
        int snr = (int)(snrVals_[rxIndex]+0.5);
        
        bool canUnsquelch = !squelchEnabled_ ||
            (squelchEnabled_ && snr >= squelchVals_[rxIndex]);
        
        FreeDVReceiveStep* castedStep = (FreeDVReceiveStep*)parallelSteps[rxIndex];
        if (snr > maxSyncFound && castedStep->getSync() != 0 && canUnsquelch)
        {
            maxSyncFound = snr;
            indexWithSync = rxIndex;
            dvWithSync = dv;
        }
        
        rxIndex++;
    }
    
    if (dvWithSync == nullptr)
    {
        // Default to the TX DV object if there's no sync.
        int index = 0;
        indexWithSync = index;
        for (auto& mode : enabledModes_)
        {
            if (mode == txMode_)
            {
                indexWithSync = index;
                break;
            }
            index++;
        }
        dvWithSync = dvObjects_[indexWithSync];
    }

skipSyncCheck:        
    struct MODEM_STATS* stats = getCurrentRxModemStats();

    int finalSync = 0;
    if (dvWithSync != nullptr)
    {    
        FreeDVReceiveStep* castedStep = (FreeDVReceiveStep*)parallelSteps[indexWithSync];

        // grab extended stats so we can plot spectrum, scatter diagram etc
        freedv_get_modem_extended_stats(dvWithSync, stats);
        rxFreqOffset_.store(stats->foff, std::memory_order_release);

        // Update sync as it may have gone stale during decode
        finalSync = castedStep->getSync() != 0;
            
        if (finalSync)
        {
            rxMode_.store(enabledModes_[indexWithSync], std::memory_order_release);  
            currentRxMode_.store(dvWithSync, std::memory_order_release);
            lastSyncRxMode_ = dvWithSync;
        } 

        *state->getSigPwrAvgFn() = castedStep->getSigPwrAvg();
    }
    else
    {
        RADEReceiveStep* castedStep = (RADEReceiveStep*)parallelSteps[0];
        finalSync = castedStep->getSync();
    }

    (*state->getRxStateFn()).store(finalSync, std::memory_order_release);
    sync_.store(finalSync, std::memory_order_release);

    return indexWithSync;
};
