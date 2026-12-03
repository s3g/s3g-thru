#pragma once

#include "thru_bore_parameters.h"
#include "thru_spectral.h"
#include <cstdint>

namespace s3g_thru_bore {

// Quadrature analysis follows the live bore. The frozen amplitudes and
// carrier pitch belong to this voice, so legato notes can play over them.
class Spectrum {
public:
    using Plan=s3g_daisy::ThruSpectralPlan;
    static constexpr unsigned controlPeriod=16;

    void reset() { *this=Spectrum{}; }

    void prepare(const std::array<float,fields>& patch,const Gesture& gesture,float rate,
                 float pitch,float tubeShape,float closing,std::uint32_t seed,float octaveRatio=1.f) {
        const float rollAmount=(gesture[roll]-.5f)*.02f*patch[rollDepth];
        const float elevation=(gesture[tilt]-.5f)*.02f*patch[elevationDepth];
        const float turn=(gesture[yaw]-.5f)*.02f*patch[yawDepth];
        const float retain=patch[freeze]*.01f;
        const bool freezeRequested=retain>=.995f;
        const float morph=freezeRequested?patch[memoryMorph]*.01f:0.f;
        const float blurAmount=std::clamp(patch[blur]*.01f+.72f*turn*(1-morph),0.f,1.f);
        const float color=std::clamp(.21f*patch[spectralTilt]*.01f+.9f*elevation,-1.f,1.f);
        const float drift=patch[partialDrift]*.01f;
        const float airLevel=gesture[breath];
        const float seconds=.075f+6.f*retain*retain*retain;
        analysis_=std::min(180.f/rate,.5f*pitch);
        smoothing_=150.f/rate;
        minimumPitch_=8.f/rate;
        spreadTarget_=blurAmount;
        widthTarget_=std::clamp(patch[width]*.008f+.75f*std::abs(rollAmount),0.f,1.f);
        levelTarget_=.45f+.55f*airLevel;
        if(!freezeRequested){frozen_=false;captureFrames_=0;}

        const bool wasFrozen=frozen_;
        const float release=wasFrozen?.045f:float(controlPeriod)/(rate*seconds+controlPeriod);
        analyzeLive_=!wasFrozen||morph>0;
        float energy=0;
        if(analyzeLive_)for(auto& b:bands_) {
            const float measured=std::sqrt(b.inPhase*b.inPhase+b.outOfPhase*b.outOfPhase)*2;
            energy+=measured;
            b.live+=(measured-b.live)*(measured>b.live?.22f:release);
            if(b.live<1e-15f)b.live=0;
        }
        if(freezeRequested&&!wasFrozen&&energy>.045f&&airLevel>.035f) {
            captureFrames_+=controlPeriod;
            if(captureFrames_>=unsigned(rate*.065f)) {
                frozen_=true;
                // Store the held pitch relative to the patch transpose.
                capturedPitch_=pitch/octaveRatio;
                for(auto& b:bands_)b.captured=b.live;
                air_.capture();
            }
        }

        // Center keeps the capture. A clockwise turn dissolves towards
        // the live spectrum, including its pitch when tracking is partial.
        const float liveMix=frozen_?std::max(0.f,turn)*morph:1.f;
        anchorTarget_=(1-liveMix)*(1-patch[pitchTrack]*.01f);
        float uncoloredPower=0,coloredPower=0;
        for(unsigned i=0;i<bands_.size();++i) {
            auto& b=bands_[i];
            const float harmonic=float(i+1);
            if(!ready_) {
                seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;
                b.sidePhase=seed;
                b.driftPhase=seed^0x9e3779b9u;
            }
            const float rank=float(i)/float(bands_.size()-1);
            const float weight=std::clamp(1+color*(rank*2-1)*1.35f,.06f,2.6f);
            const float brightness=.70f+.45f*tubeShape;
            const float taper=(1-rank*.35f)*(1-closing*rank*.70f);
            const float air=.018f*airLevel*(1-rank*.62f);
            const float amplitude=b.captured+(b.live-b.captured)*liveMix;
            const float level=(amplitude+air)*brightness*taper;
            b.targetGain=level*weight;
            uncoloredPower+=level*level;
            coloredPower+=b.targetGain*b.targetGain;
            b.splitRate=(1.2f+1.9f*harmonic+harmonic*harmonic*.23f)*(1.1f+1.8f*blurAmount)/rate;
            b.splitRatio=blurAmount*(.025f+.016f*rank)+.075f*rollAmount*(rank*2-1);
            b.targetPan=std::clamp(rollAmount*(1-rank*.67f)+((i&1)?-.34f:.34f),-1.f,1.f);
            // Keep the fundamental steady and give each upper partial a
            // different slow drift rate, starting at a per-note phase.
            b.driftPhase+=std::uint32_t((.12f+.033f*harmonic*harmonic)*phaseUnits*controlPeriod/rate);
            b.driftTarget=drift*rank*(.016f+.045f*std::abs(rollAmount))
                *sineAt(Plan::get().sine,b.driftPhase);
        }
        const float compensation=std::clamp(std::sqrt(
            (uncoloredPower+1e-6f)/(coloredPower+1e-6f)),.6f,1.6f);
        for(auto& b:bands_)b.targetGain*=compensation;
        air_.prepare(rate,patch[frozenAir]*.01f,elevation,liveMix,freezeRequested&&!frozen_);
        if(!ready_) {
            spread_=spreadTarget_;
            width_=widthTarget_;
            level_=levelTarget_;
            ready_=true;
        }
    }

    std::array<float,2> tick(float input,float fundamental,float noise=0,float noiseLevel=0,float octaveRatio=1.f) {
        const auto& sine=Plan::get().sine;
        spread_+=(spreadTarget_-spread_)*smoothing_;
        width_+=(widthTarget_-width_)*smoothing_;
        level_+=(levelTarget_-level_)*smoothing_;
        anchor_+=(anchorTarget_-anchor_)*smoothing_;
        if(anchor_<1e-6f)anchor_=0;
        const float heldPitch=std::clamp(capturedPitch_*octaveRatio,minimumPitch_,.2f);
        const float centerPitch=fundamental+(heldPitch-fundamental)*anchor_;
        float mid=0,side=0;
        for(unsigned i=0;i<bands_.size();++i) {
            auto& b=bands_[i];
            const float harmonic=float(i+1);
            b.driftRatio+=(b.driftTarget-b.driftRatio)*smoothing_;
            const float frequency=centerPitch*harmonic*(1+b.driftRatio);
            const float guard=std::clamp((.37f-frequency)*25.f,0.f,1.f);
            b.gain+=(b.targetGain*guard-b.gain)*smoothing_;
            b.pan+=(b.targetPan-b.pan)*smoothing_;
            b.phase+=phaseStep(frequency);
            const float sinCarrier=sineAt(sine,b.phase);
            const float cosCarrier=sineAt(sine,b.phase+0x40000000u);
            if(analyzeLive_) {
                float sinAnalysis=sinCarrier,cosAnalysis=cosCarrier;
                if(anchor_>0||std::abs(b.driftRatio)>1e-7f) {
                    b.analysisPhase+=phaseStep(fundamental*harmonic);
                    sinAnalysis=sineAt(sine,b.analysisPhase);
                    cosAnalysis=sineAt(sine,b.analysisPhase+0x40000000u);
                } else {
                    b.analysisPhase=b.phase;
                }
                b.inPhase+=(input*sinAnalysis-b.inPhase)*analysis_;
                b.outOfPhase+=(input*cosAnalysis-b.outOfPhase)*analysis_;
            } else {
                b.analysisPhase=b.phase;
            }
            const float split=std::clamp(b.splitRate+frequency*b.splitRatio,-.12f,.12f);
            b.sidePhase+=std::uint32_t(std::int32_t(split*phaseUnits));
            const float sinSide=sineAt(sine,b.sidePhase);
            const float cosSide=sineAt(sine,b.sidePhase+0x40000000u);
            const float carrier=sinCarrier*(1-spread_+spread_*cosSide);
            mid+=b.gain*carrier;
            side+=b.gain*(b.pan*carrier+spread_*cosCarrier*sinSide*.78f);
        }
        mid+=air_.tick(noise,noiseLevel,smoothing_);
        return {mid*level_*1.35f,side*width_*level_*1.35f};
    }

private:
    // Three broad bands re-excite the captured noise balance with fresh
    // turbulence. This leaves a moving air texture under held harmonics.
    class Air {
    public:
        void prepare(float rate,float amount,float elevation,float liveMix,bool awaitingCapture) {
            enabled_=amount>1e-5f||active_||awaitingCapture;
            if(!enabled_)return;
            if(rate!=rate_) {
                rate_=rate;
                constexpr std::array<float,3> cutoffs{320,1500,4300};
                for(unsigned i=0;i<cutoffs.size();++i)
                    bands_[i].filter=1-std::exp(-6.2831853f*cutoffs[i]/rate);
            }
            active_=amount>1e-5f;
            for(unsigned i=0;i<bands_.size();++i) {
                auto& band=bands_[i];
                const float distance=std::abs(float(i)-(1+elevation));
                const float color=1.52f-.58f*distance;
                const float power=band.captured+(band.power-band.captured)*liveMix;
                band.target=amount*color*std::sqrt(std::max(0.f,power))
                    *std::array<float,3>{8.5f,7.2f,4.1f}[i];
                active_|=std::abs(band.gain)>1e-6f;
            }
        }

        void capture() {
            for(auto& band:bands_)band.captured=band.power;
        }

        float tick(float noise,float level,float smoothing) {
            if(!enabled_)return 0;
            float previous=0,output=0;
            for(auto& band:bands_) {
                band.low+=(noise-band.low)*band.filter;
                const float sample=band.low-previous;
                previous=band.low;
                const float input=sample*level;
                band.power+=(input*input-band.power)*smoothing;
                band.gain+=(band.target-band.gain)*smoothing;
                output+=sample*band.gain;
            }
            return output;
        }

    private:
        struct Band {
            float filter=0,low=0,power=0,captured=0,gain=0,target=0;
        };
        std::array<Band,3> bands_{};
        float rate_=0;
        bool active_=false,enabled_=false;
    };

    struct Band {
        std::uint32_t phase=0,sidePhase=0,analysisPhase=0,driftPhase=0;
        float inPhase=0,outOfPhase=0,live=0,captured=0,gain=0,targetGain=0;
        float splitRate=0,splitRatio=0,pan=0,targetPan=0,driftRatio=0,driftTarget=0;
    };
    std::array<Band,6> bands_{};
    Air air_{};
    unsigned captureFrames_=0;
    bool ready_=false,frozen_=false,analyzeLive_=true;
    float analysis_=0,smoothing_=0,minimumPitch_=0;
    float capturedPitch_=0,anchor_=0,anchorTarget_=0;
    float spread_=0,spreadTarget_=0,width_=0,widthTarget_=0,level_=0,levelTarget_=0;

    static constexpr float phaseUnits=4294967296.f;

    static std::uint32_t phaseStep(float frequency) {
        return std::uint32_t(std::clamp(frequency,0.f,.42f)*phaseUnits);
    }

    static float sineAt(const std::array<float,4097>& sine,std::uint32_t phase) {
        const unsigned index=phase>>20;
        const float fraction=float(phase&0xfffffu)*(1.f/1048576.f);
        return sine[index]+(sine[index+1]-sine[index])*fraction;
    }
};

}
