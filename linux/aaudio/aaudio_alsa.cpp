#include "AAudio.h"
#include "celular_usb.h"

#include <alsa/asoundlib.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <ctime>
#include <thread>

struct AAudioStreamBuilder
{
    int direccion = AAUDIO_DIRECTION_OUTPUT, aparato = 0, formato = AAUDIO_FORMAT_PCM_FLOAT, canales = 2, frecuencia = 0;
    AAudioStream_dataCallback pedir = nullptr;
    AAudioStream_errorCallback fallar = nullptr;
    void *quienPide = nullptr, *quienFalla = nullptr;
};

struct AAudioStream : AAudioStreamBuilder
{
    explicit AAudioStream(const AAudioStreamBuilder &b) : AAudioStreamBuilder(b) {}
    snd_pcm_t *pcm = nullptr;
    snd_pcm_uframes_t periodo = 0, reserva = 0;
    std::thread hilo;
    std::atomic<bool> seguir{false};
    std::atomic<int64_t> cuadros{0};      // escritos o leídos
    std::atomic<int> cortes{0};
    std::shared_ptr<CelularUsb> celular;  // si es el micrófono de un celular no hay pcm
    int64_t desde = 0, cursor = 0;        // en cuadros del celular
    bool usando = false;
    int bytes() const { return canales * (formato == AAUDIO_FORMAT_PCM_FLOAT ? 4 : 2); }

    void sonar()                          // hilo de la salida
    {
        std::vector<char> parte(periodo * size_t(bytes()));
        while (seguir.load()) {
            pedir(this, quienPide, parte.data(), int32_t(periodo));
            const char *p = parte.data();
            snd_pcm_uframes_t faltan = periodo;
            while (faltan > 0 && seguir.load()) {
                const snd_pcm_sframes_t n = snd_pcm_writei(pcm, p, faltan);
                if (n < 0) {
                    if (n == -EPIPE)
                        ++cortes;
                    if (snd_pcm_recover(pcm, int(n), 1) < 0) {     // ej.: se desenchufó
                        if (fallar)
                            fallar(this, quienFalla, int32_t(n));
                        return;
                    }
                    continue;
                }
                p += n * bytes();
                faltan -= snd_pcm_uframes_t(n);
                cuadros += n;
            }
        }
    }
};

aaudio_result_t AAudio_createStreamBuilder(AAudioStreamBuilder **b) { *b = new AAudioStreamBuilder; return AAUDIO_OK; }
aaudio_result_t AAudioStreamBuilder_delete(AAudioStreamBuilder *b) { delete b; return AAUDIO_OK; }

const char *AAudio_convertResultToText(aaudio_result_t r)
{
    if (r == AAUDIO_ERROR_INVALID_FORMAT)
        return "la placa de sonido no acepta el formato";
    if (r == AAUDIO_ERROR_INVALID_RATE)
        return "la placa de sonido no acepta la frecuencia";
    if (r == AAUDIO_ERROR_CELULAR) {
        thread_local std::string texto;
        texto = CelularUsb::ultimoError();
        return texto.empty() ? "se cortó la conexión con el celular" : texto.c_str();
    }
    return snd_strerror(r);
}

void AAudioStreamBuilder_setDirection(AAudioStreamBuilder *b, int32_t v) { b->direccion = v; }
void AAudioStreamBuilder_setDeviceId(AAudioStreamBuilder *b, int32_t v) { b->aparato = v; }
void AAudioStreamBuilder_setFormat(AAudioStreamBuilder *b, int32_t v) { b->formato = v; }
void AAudioStreamBuilder_setChannelCount(AAudioStreamBuilder *b, int32_t v) { b->canales = v; }
void AAudioStreamBuilder_setSampleRate(AAudioStreamBuilder *b, int32_t v) { b->frecuencia = v; }
void AAudioStreamBuilder_setDataCallback(AAudioStreamBuilder *b, AAudioStream_dataCallback f, void *quien)
{
    b->pedir = f;
    b->quienPide = quien;
}
void AAudioStreamBuilder_setErrorCallback(AAudioStreamBuilder *b, AAudioStream_errorCallback f, void *quien)
{
    b->fallar = f;
    b->quienFalla = quien;
}

aaudio_result_t AAudioStreamBuilder_openStream(AAudioStreamBuilder *b, AAudioStream **salida)
{
    const bool entrada = b->direccion == AAUDIO_DIRECTION_INPUT;
    if (entrada && b->aparato >= CelularUsb::kPrimerId) {
        const std::shared_ptr<CelularUsb> c = CelularUsb::buscar(b->aparato);
        if (!c)
            return AAUDIO_ERROR_CELULAR;
        if (b->formato != AAUDIO_FORMAT_PCM_I16 || b->canales != 1)
            return AAUDIO_ERROR_INVALID_FORMAT;
        if (b->frecuencia > 0 && b->frecuencia != CelularUsb::kFrecuencia)
            return AAUDIO_ERROR_INVALID_RATE;
        AAudioStream *s = new AAudioStream(*b);
        s->celular = c;
        s->frecuencia = CelularUsb::kFrecuencia;
        s->periodo = CelularUsb::kFrecuencia / 100;
        s->reserva = s->periodo * 4;
        *salida = s;
        return AAUDIO_OK;
    }
    char nombre[40] = "default";
    if (b->aparato > 0)
        std::snprintf(nombre, sizeof nombre, "plughw:%d,%d", (b->aparato - 1) / 64, (b->aparato - 1) % 64);
    AAudioStream *s = new AAudioStream(*b);
    int r = snd_pcm_open(&s->pcm, nombre, entrada ? SND_PCM_STREAM_CAPTURE : SND_PCM_STREAM_PLAYBACK,
                         entrada ? SND_PCM_NONBLOCK : 0);
    if (r < 0) {
        delete s;
        return r;
    }
    snd_pcm_hw_params_t *hw;
    snd_pcm_hw_params_alloca(&hw);
    unsigned frecuencia = b->frecuencia > 0 ? unsigned(b->frecuencia) : 48000;
    unsigned periodos = 4;
    s->periodo = frecuencia / 100;        // 10 ms
    const auto paso = [&r](int v) { r = v; return v >= 0; };
    if (paso(snd_pcm_hw_params_any(s->pcm, hw))
        && paso(snd_pcm_hw_params_set_access(s->pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED))
        && paso(snd_pcm_hw_params_set_format(s->pcm, hw, b->formato == AAUDIO_FORMAT_PCM_FLOAT ? SND_PCM_FORMAT_FLOAT
                                                                                               : SND_PCM_FORMAT_S16))
        && paso(snd_pcm_hw_params_set_channels(s->pcm, hw, unsigned(b->canales)))
        && paso(snd_pcm_hw_params_set_rate_near(s->pcm, hw, &frecuencia, nullptr))
        && paso(snd_pcm_hw_params_set_period_size_near(s->pcm, hw, &s->periodo, nullptr))
        && paso(snd_pcm_hw_params_set_periods_near(s->pcm, hw, &periodos, nullptr))
        && paso(snd_pcm_hw_params(s->pcm, hw)))
        paso(snd_pcm_get_params(s->pcm, &s->reserva, &s->periodo));
    if (r < 0) {
        snd_pcm_close(s->pcm);
        delete s;
        return r;
    }
    s->frecuencia = int(frecuencia);
    *salida = s;
    return AAUDIO_OK;
}

aaudio_result_t AAudioStream_requestStart(AAudioStream *s)
{
    if (s->celular) {
        s->celular->conectar();
        if (!s->usando)
            s->celular->usar(true);
        s->usando = true;
        s->desde = s->cursor = s->celular->total();
        return AAUDIO_OK;
    }
    if (s->direccion == AAUDIO_DIRECTION_INPUT)
        return snd_pcm_start(s->pcm);
    if (!s->hilo.joinable()) {
        s->seguir.store(true);
        s->hilo = std::thread(&AAudioStream::sonar, s);
    }
    return AAUDIO_OK;
}

aaudio_result_t AAudioStream_requestStop(AAudioStream *s)
{
    if (s->celular) {
        if (s->usando)
            s->celular->usar(false);
        s->usando = false;
        return AAUDIO_OK;
    }
    s->seguir.store(false);
    if (s->hilo.joinable())
        s->hilo.join();
    snd_pcm_drop(s->pcm);
    return AAUDIO_OK;
}

aaudio_result_t AAudioStream_close(AAudioStream *s)
{
    AAudioStream_requestStop(s);
    if (s->pcm)
        snd_pcm_close(s->pcm);
    delete s;
    return AAUDIO_OK;
}

aaudio_result_t AAudioStream_read(AAudioStream *s, void *datos, int32_t cuadros, int64_t esperaNs)
{
    if (s->celular) {
        const int n = s->celular->leer(s->cursor, static_cast<int16_t *>(datos), cuadros, int(esperaNs / 1000000));
        if (n < 0)
            return AAUDIO_ERROR_CELULAR;
        s->cuadros += n;
        return n;
    }
    snd_pcm_sframes_t n = snd_pcm_readi(s->pcm, datos, snd_pcm_uframes_t(cuadros));
    if (n == -EAGAIN) {
        const int hay = snd_pcm_wait(s->pcm, int(esperaNs / 1000000));
        if (hay == 0)
            return 0;
        n = hay < 0 ? hay : snd_pcm_readi(s->pcm, datos, snd_pcm_uframes_t(cuadros));
    }
    if (n == -EAGAIN)
        return 0;
    if (n < 0) {
        ++s->cortes;
        const int r = snd_pcm_recover(s->pcm, int(n), 1);
        if (r < 0)
            return r;
        snd_pcm_start(s->pcm);
        return 0;
    }
    s->cuadros += n;
    return int32_t(n);
}

aaudio_result_t AAudioStream_getTimestamp(AAudioStream *s, int, int64_t *cuadro, int64_t *ns)
{
    if (s->celular) {
        if (!s->celular->momento(cuadro, ns))
            return AAUDIO_ERROR_CELULAR;
        *cuadro -= s->desde;
        return AAUDIO_OK;
    }
    snd_pcm_sframes_t demora = 0;
    const int r = snd_pcm_delay(s->pcm, &demora);
    if (r < 0)
        return r;
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    // Lo escrito que todavía no salió, o lo que ya entró y falta leer
    *cuadro = s->cuadros.load() + (s->direccion == AAUDIO_DIRECTION_INPUT ? demora : -demora);
    *ns = int64_t(t.tv_sec) * 1000000000LL + t.tv_nsec;
    return AAUDIO_OK;
}

int32_t AAudioStream_getSampleRate(AAudioStream *s) { return s->frecuencia; }
int32_t AAudioStream_getChannelCount(AAudioStream *s) { return s->canales; }
int32_t AAudioStream_getFormat(AAudioStream *s) { return s->formato; }
int32_t AAudioStream_getDeviceId(AAudioStream *s) { return s->aparato; }
int64_t AAudioStream_getFramesRead(AAudioStream *s) { return s->cuadros.load(); }
int32_t AAudioStream_getFramesPerBurst(AAudioStream *s) { return int32_t(s->periodo); }
int32_t AAudioStream_getXRunCount(AAudioStream *s) { return s->cortes.load(); }
int32_t AAudioStream_getBufferSizeInFrames(AAudioStream *s) { return int32_t(s->reserva); }
int32_t AAudioStream_getBufferCapacityInFrames(AAudioStream *s) { return int32_t(s->reserva); }
aaudio_result_t AAudioStream_setBufferSizeInFrames(AAudioStream *s, int32_t) { return int32_t(s->reserva); }   // fija

// Las placas listan todas las salidas HDMI, aunque no haya nada enchufado
static bool hdmiConectado(snd_ctl_t *ctl, int dev)
{
    snd_ctl_elem_value_t *v;
    snd_ctl_elem_value_alloca(&v);
    char nombre[64];
    std::snprintf(nombre, sizeof nombre, "HDMI/DP,pcm=%d Jack", dev);
    snd_ctl_elem_value_set_interface(v, SND_CTL_ELEM_IFACE_CARD);
    snd_ctl_elem_value_set_name(v, nombre);
    return snd_ctl_elem_read(ctl, v) < 0 || snd_ctl_elem_value_get_boolean(v, 0);
}

std::vector<AparatoAlsa> aparatosAlsa(bool entradas)
{
    std::vector<AparatoAlsa> lista;
    for (int placa = -1; snd_card_next(&placa) >= 0 && placa >= 0;) {
        char hw[16];
        std::snprintf(hw, sizeof hw, "hw:%d", placa);
        snd_ctl_t *ctl = nullptr;
        if (snd_ctl_open(&ctl, hw, SND_CTL_NONBLOCK) < 0)
            continue;
        snd_ctl_card_info_t *info;
        snd_ctl_card_info_alloca(&info);
        snd_pcm_info_t *pcm;
        snd_pcm_info_alloca(&pcm);
        const bool usb = snd_ctl_card_info(ctl, info) >= 0
                         && std::string(snd_ctl_card_info_get_driver(info)) == "USB-Audio";
        for (int dev = -1; snd_ctl_pcm_next_device(ctl, &dev) >= 0 && dev >= 0;) {
            snd_pcm_info_set_device(pcm, unsigned(dev));
            snd_pcm_info_set_subdevice(pcm, 0);
            snd_pcm_info_set_stream(pcm, entradas ? SND_PCM_STREAM_CAPTURE : SND_PCM_STREAM_PLAYBACK);
            if (snd_ctl_pcm_info(ctl, pcm) < 0)
                continue;
            AparatoAlsa a;
            a.id = placa * 64 + dev + 1;
            a.nombre = snd_pcm_info_get_name(pcm);
            const bool hdmi = std::string(snd_pcm_info_get_id(pcm)).find("HDMI") != std::string::npos;   // el nombre es el del monitor
            if (hdmi && !hdmiConectado(ctl, dev))
                continue;
            a.tipo = usb ? "usb" : hdmi ? "hdmi" : "parlante";
            if (usb)
                a.nombre = snd_ctl_card_info_get_name(info);
            lista.push_back(a);
        }
        snd_ctl_close(ctl);
    }
    return lista;
}

// ---------- Celular por USB ----------

std::vector<CelularEnchufado> celularesEnchufados()
{
    std::vector<CelularEnchufado> lista;
    for (const CelularUsb::Aparato &a : CelularUsb::enchufados())
        lista.push_back({a.id, a.serie, a.nombre});
    return lista;
}

void conectarCelular(int id)
{
    if (const std::shared_ptr<CelularUsb> c = CelularUsb::buscar(id))
        c->conectar();
}

int estadoCelular(int id)
{
    const std::shared_ptr<CelularUsb> c = CelularUsb::buscar(id);
    if (!c)
        return 1;
    const CelularUsb::Estado e = c->estado();
    return e == CelularUsb::Listo ? 1 : e == CelularUsb::Conectando ? 0 : -1;
}

std::string errorCelular() { return CelularUsb::ultimoError(); }
