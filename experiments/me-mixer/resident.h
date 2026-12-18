#ifndef PSP_MIXER_RESIDENT_H
#define PSP_MIXER_RESIDENT_H

enum {
    MIXER_TRIAL_REJECT_EXPORT = 1u << 26,
    MIXER_TRIAL_RESIDENT = 1u << 30,
};
void MixerResident_Stats(unsigned* out);

#endif
