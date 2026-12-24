// Las pocas funciones de stb_vorbis.c que usa el plugin, copiadas de ahí.
// No incluir el .c desde otro archivo: qmake deja de compilar los que están incluidos.
#ifndef STB_VORBIS_H
#define STB_VORBIS_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct stb_vorbis stb_vorbis;
typedef struct stb_vorbis_alloc stb_vorbis_alloc;

typedef struct
{
    unsigned int sample_rate;
    int channels;
    unsigned int setup_memory_required;
    unsigned int setup_temp_memory_required;
    unsigned int temp_memory_required;
    int max_frame_size;
} stb_vorbis_info;

stb_vorbis *stb_vorbis_open_filename(const char *filename, int *error, const stb_vorbis_alloc *alloc_buffer);
stb_vorbis_info stb_vorbis_get_info(stb_vorbis *f);
int stb_vorbis_get_samples_short_interleaved(stb_vorbis *f, int channels, short *buffer, int num_shorts);
void stb_vorbis_close(stb_vorbis *f);

#ifdef __cplusplus
}
#endif

#endif // STB_VORBIS_H
