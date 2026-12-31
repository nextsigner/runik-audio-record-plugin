#ifndef RUNIK_AAUDIO_ALSA_H
#define RUNIK_AAUDIO_ALSA_H

// La parte de AAudio (Android) que usa este plugin, hecha con ALSA para Runik Linux.
// Los nombres son los de Android, así el resto del plugin es igual en los dos sistemas.

#include <cstdint>
#include <string>
#include <vector>

struct AAudioStream;
struct AAudioStreamBuilder;
typedef int32_t aaudio_result_t;
typedef int32_t aaudio_data_callback_result_t;
typedef aaudio_data_callback_result_t (*AAudioStream_dataCallback)(AAudioStream *, void *, void *, int32_t);
typedef void (*AAudioStream_errorCallback)(AAudioStream *, void *, aaudio_result_t);

enum { AAUDIO_OK = 0, AAUDIO_ERROR_INVALID_FORMAT = -883, AAUDIO_ERROR_INVALID_RATE = -880,
       AAUDIO_ERROR_CELULAR = -870 };   // los demás son los de ALSA
enum { AAUDIO_CALLBACK_RESULT_CONTINUE = 0 };
enum { AAUDIO_DIRECTION_OUTPUT = 0, AAUDIO_DIRECTION_INPUT = 1 };
enum { AAUDIO_FORMAT_PCM_I16 = 1, AAUDIO_FORMAT_PCM_FLOAT = 2 };
enum { AAUDIO_SHARING_MODE_SHARED = 1, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY = 12 };
enum { AAUDIO_INPUT_PRESET_GENERIC = 1, AAUDIO_INPUT_PRESET_VOICE_RECOGNITION = 6 };

aaudio_result_t AAudio_createStreamBuilder(AAudioStreamBuilder **b);
const char *AAudio_convertResultToText(aaudio_result_t r);
void AAudioStreamBuilder_setDirection(AAudioStreamBuilder *b, int32_t v);
void AAudioStreamBuilder_setDeviceId(AAudioStreamBuilder *b, int32_t v);     // 0 = la normal
void AAudioStreamBuilder_setFormat(AAudioStreamBuilder *b, int32_t v);
void AAudioStreamBuilder_setChannelCount(AAudioStreamBuilder *b, int32_t v);
void AAudioStreamBuilder_setSampleRate(AAudioStreamBuilder *b, int32_t v);
inline void AAudioStreamBuilder_setSharingMode(AAudioStreamBuilder *, int32_t) {}
inline void AAudioStreamBuilder_setPerformanceMode(AAudioStreamBuilder *, int32_t) {}
inline void AAudioStreamBuilder_setInputPreset(AAudioStreamBuilder *, int32_t) {}
void AAudioStreamBuilder_setDataCallback(AAudioStreamBuilder *b, AAudioStream_dataCallback f, void *quien);
void AAudioStreamBuilder_setErrorCallback(AAudioStreamBuilder *b, AAudioStream_errorCallback f, void *quien);
aaudio_result_t AAudioStreamBuilder_openStream(AAudioStreamBuilder *b, AAudioStream **s);
aaudio_result_t AAudioStreamBuilder_delete(AAudioStreamBuilder *b);

aaudio_result_t AAudioStream_requestStart(AAudioStream *s);
aaudio_result_t AAudioStream_requestStop(AAudioStream *s);
aaudio_result_t AAudioStream_close(AAudioStream *s);
aaudio_result_t AAudioStream_read(AAudioStream *s, void *datos, int32_t cuadros, int64_t esperaNs);
aaudio_result_t AAudioStream_getTimestamp(AAudioStream *s, int reloj, int64_t *cuadro, int64_t *ns);
int32_t AAudioStream_getSampleRate(AAudioStream *s);
int32_t AAudioStream_getChannelCount(AAudioStream *s);
int32_t AAudioStream_getFormat(AAudioStream *s);
int32_t AAudioStream_getDeviceId(AAudioStream *s);
int64_t AAudioStream_getFramesRead(AAudioStream *s);
int32_t AAudioStream_getFramesPerBurst(AAudioStream *s);
int32_t AAudioStream_getXRunCount(AAudioStream *s);
int32_t AAudioStream_getBufferSizeInFrames(AAudioStream *s);
int32_t AAudioStream_getBufferCapacityInFrames(AAudioStream *s);
aaudio_result_t AAudioStream_setBufferSizeInFrames(AAudioStream *s, int32_t cuadros);

// Las placas de sonido conectadas. El id sirve para AAudioStreamBuilder_setDeviceId
struct AparatoAlsa
{
    int id = 0;
    std::string tipo;      // parlante (la placa del equipo), usb o hdmi
    std::string nombre;
};
std::vector<AparatoAlsa> aparatosAlsa(bool entradas);

// El micrófono de un celular enchufado por USB (celular_usb.h). Su id también sirve para setDeviceId.
// Conectarlo tarda un par de segundos: conviene esperar a que estadoCelular() diga que está listo
struct CelularEnchufado
{
    int id = 0;
    std::string serie, nombre;
};
std::vector<CelularEnchufado> celularesEnchufados();
void conectarCelular(int id);
int estadoCelular(int id);            // 1 listo, 0 conectando, -1 no se pudo (ver errorCelular). Los demás aparatos, 1
std::string errorCelular();

#endif // RUNIK_AAUDIO_ALSA_H
