#pragma once
// Shared stock-voice names; the default is resolved by say on every invocation.
static const char *const voice_names[] = {
    "alba", "azelma", "cosette", "eponine", "fantine", "javert", "jean", "marius"
};
static inline int voice_known(const char *name) {
    for (unsigned i=0; i<sizeof voice_names/sizeof *voice_names; i++)
        if (seq(name, voice_names[i])) return 1;
    return 0;
}
static inline int voice_installed(const char *name) {
    char p[128] = "/models/pocket-tts/embeddings/";
    if (!voice_known(name)) return 0;
    scat(p,name); scat(p,".safetensors");
    return file_size_abs(p)>0;
}
static inline void voice_default(char out[32]) {
    scpy(out,"alba");
    i64 size = file_size_abs("/home/.voice");
    if (size<=0 || size>=32) return;
    char buf[32];
    if (!read_abs("/home/.voice",buf,size,0)) return;
    buf[size]=0;
    while (size && (buf[size-1]=='\n' || buf[size-1]=='\r' || buf[size-1]==' ')) buf[--size]=0;
    if (voice_known(buf)) scpy(out,buf);
    else print("say: invalid /home/.voice; using alba\n");
}
