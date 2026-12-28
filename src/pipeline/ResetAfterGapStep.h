//=========================================================================
// Name:            ResetAfterGapStep.h
// Purpose:         Resets a pipeline step when it resumes after being switched out.
//
// Authors:         Mooneer Salem
// License:
//
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions
// are met:
//
// - Redistributions of source code must retain the above copyright
// notice, this list of conditions and the following disclaimer.
//
// - Redistributions in binary form must reproduce the above copyright
// notice, this list of conditions and the following disclaimer in the
// documentation and/or other materials provided with the distribution.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
// ``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
// LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
// A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER
// OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
// EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
// PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
// PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
// LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
// NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
// SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
//
//=========================================================================

#ifndef AUDIO_PIPELINE__RESET_AFTER_GAP_STEP_H
#define AUDIO_PIPELINE__RESET_AFTER_GAP_STEP_H

#include <cstdint>
#include <memory>

#include "IPipelineStep.h"

// Runs a step, resetting it first whenever the enclosing pipeline ran
// without it since the last time it ran -- i.e. an EitherOrStep around it
// had switched it out for a while.
//
// TxRxThread wraps the RX demodulator in one of these. Half-duplex TX (and
// the wait for the radio to return to RX after it), analog mode and TX/voice
// keyer monitoring all switch the demodulator out, and the gap is not a
// whole number of modem frames. The RADE text decoder's position in the
// transmitter's callsign cycle -- and the combining accumulators indexed by
// it -- is then stale, while sync can still read 1 the moment RX resumes, so
// nothing in the step itself notices. freedv-backend's reporting protocol
// (section 1.10) asks applications to reset() the RX step at that point.
class ResetAfterGapStep : public IPipelineStep
{
public:
    // Takes ownership of step. *pipelineRuns must be bumped once per execute()
    // of the enclosing pipeline, before it runs.
    ResetAfterGapStep(IPipelineStep* step, const uint64_t* pipelineRuns)
        : step_(step)
        , pipelineRuns_(pipelineRuns)
        , lastRun_(0)
        , hasRun_(false)
    {
        // empty
    }

    virtual int getInputSampleRate() const FREEDV_NONBLOCKING override { return step_->getInputSampleRate(); }
    virtual int getOutputSampleRate() const FREEDV_NONBLOCKING override { return step_->getOutputSampleRate(); }

    virtual short* execute(short* inputSamples, int numInputSamples, int* numOutputSamples) FREEDV_NONBLOCKING override
    {
        uint64_t thisRun = *pipelineRuns_;
        if (hasRun_ && thisRun != lastRun_ + 1)
        {
            step_->reset();
        }
        hasRun_ = true;
        lastRun_ = thisRun;
        return step_->execute(inputSamples, numInputSamples, numOutputSamples);
    }

    virtual void reset() FREEDV_NONBLOCKING override
    {
        step_->reset();
    }

private:
    std::unique_ptr<IPipelineStep> step_;
    const uint64_t* pipelineRuns_;
    uint64_t lastRun_;
    bool hasRun_;
};

#endif // AUDIO_PIPELINE__RESET_AFTER_GAP_STEP_H
