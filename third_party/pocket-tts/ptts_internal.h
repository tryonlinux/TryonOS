#ifndef PTTS_INTERNAL_H
#define PTTS_INTERNAL_H

#include "ptts_safetensors.h"
#include "ptts_spm.h"

struct ptts_ctx {
    char *model_dir;
    char *weights_path;
    safetensors_file_t *weights;
    char *tokenizer_path;
    ptts_spm *tokenizer;
    int sample_rate;
    /* TryonOS: kept between calls, so each sentence doesn't rebuild them (see TRYONOS.md) */
    struct ptts_flowlm *flowlm;
    struct ptts_mimi *mimi;
    char voice_name[8][64];
    float *voice_cond[8];
    int voice_len[8];
    int num_voices;
};

int ptts_timing_enabled(void);
double ptts_time_ms(void);

#endif /* PTTS_INTERNAL_H */
