#include "sonido.h"
#include "ogg.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <numeric>

#define DR_MP3_IMPLEMENTATION
#define DR_WAV_IMPLEMENTATION
#define DR_FLAC_IMPLEMENTATION
#include "../dr_libs/dr_flac.h"
#include "../dr_libs/dr_mp3.h"
#include "../dr_libs/dr_wav.h"
#define STB_VORBIS_HEADER_ONLY
#include "../stb/stb_vorbis.c"

void Sonido::calcularPicos()
{
    const int64_t total = cuadros();
    picos.assign(size_t((total + kPorPico - 1) / kPorPico), 0);
    for (size_t p = 0; p < picos.size(); ++p) {
        const size_t desde = p * kPorPico * size_t(canales);
        const size_t hasta = std::min(datos.size(), desde + size_t(kPorPico * canales));
        int m = 0;
        for (size_t i = desde; i < hasta; ++i)
            m = std::max(m, std::abs(int(datos[i])));
        picos[p] = int16_t(std::min(m, 32767));
    }
}

// ---------- Cambio de frecuencia (filtro sinc con ventana) ----------

static std::vector<int16_t> convertir(const std::vector<int16_t> &e, int canales, int de, int a,
                                      const std::atomic<bool> &cancelar)
{
    const int mcd = std::gcd(de, a);
    const int64_t sube = a / mcd, baja = de / mcd;
    const int fases = int(std::min<int64_t>(sube, 1024));
    const double corte = std::min(1.0, double(a) / de) * 0.95;
    const int medio = int(std::ceil(16 / std::min(1.0, double(a) / de)));   // muestras a cada lado
    const int largo = medio * 2;

    std::vector<float> tabla(size_t(fases) * size_t(largo));
    for (int f = 0; f < fases; ++f) {
        double suma = 0;
        for (int i = 0; i < largo; ++i) {
            const double x = (i - medio + 1) - double(f) / fases;
            const double s = std::abs(x) < 1e-9 ? 1.0 : std::sin(M_PI * x * corte) / (M_PI * x * corte);
            const double v = std::abs(x) >= medio ? 0.0 : 0.5 + 0.5 * std::cos(M_PI * x / medio);
            tabla[size_t(f) * largo + i] = float(s * v);
            suma += s * v;
        }
        for (int i = 0; i < largo; ++i)
            tabla[size_t(f) * largo + i] = float(tabla[size_t(f) * largo + i] / suma);
    }

    const int64_t n = int64_t(e.size()) / canales;
    const int64_t total = n * sube / baja;
    std::vector<int16_t> r(size_t(total * canales));
    for (int64_t k = 0; k < total; ++k) {
        if ((k & 0xffff) == 0 && cancelar.load())
            return {};
        const int64_t punto = k * baja;
        const int64_t base = punto / sube;
        const float *h = &tabla[size_t((punto % sube) * fases / sube) * size_t(largo)];
        const int64_t primero = base - medio + 1;
        const int desde = int(std::max<int64_t>(0, -primero));
        const int hasta = int(std::min<int64_t>(largo, n - primero));
        for (int c = 0; c < canales; ++c) {
            float s = 0;
            const int16_t *p = e.data() + primero * canales + c;
            for (int i = desde; i < hasta; ++i)
                s += h[i] * p[i * canales];
            r[size_t(k * canales + c)] = int16_t(std::lround(std::clamp(s, -32768.0f, 32767.0f)));
        }
    }
    return r;
}

// ---------- Lectura ----------

// Lee de a partes con "leer(destino, cuadros)" y deja 1 o 2 canales
template<typename Leer>
static bool leerTodo(Leer leer, int canales, int frecuencia, Sonido &s, std::string &error,
                     const std::atomic<bool> &cancelar)
{
    if (canales < 1 || frecuencia < 4000 || frecuencia > 400000) {
        error = "El archivo de audio no es válido";
        return false;
    }
    s.canales = std::min(canales, 2);
    s.datos.clear();
    const uint64_t tope = uint64_t(Sonido::kMaximoMinutos) * 60 * uint64_t(frecuencia);
    constexpr size_t kParte = 16384;
    std::vector<int16_t> parte(kParte * size_t(canales));
    uint64_t total = 0;
    while (!cancelar.load()) {
        const uint64_t n = leer(parte.data(), kParte);
        if (n == 0)
            break;
        total += n;
        if (total > tope) {
            error = "El audio dura más de " + std::to_string(Sonido::kMaximoMinutos) + " minutos";
            return false;
        }
        if (canales <= 2) {
            s.datos.insert(s.datos.end(), parte.begin(), parte.begin() + ptrdiff_t(n * uint64_t(canales)));
        } else {
            for (uint64_t i = 0; i < n; ++i) {      // más de 2 canales: los dos primeros
                s.datos.push_back(parte[size_t(i) * size_t(canales)]);
                s.datos.push_back(parte[size_t(i) * size_t(canales) + 1]);
            }
        }
    }
    if (cancelar.load())
        return false;
    if (total == 0) {
        error = "El archivo no tiene audio";
        return false;
    }
    if (frecuencia != Sonido::kFrecuencia)
        s.datos = convertir(s.datos, s.canales, frecuencia, Sonido::kFrecuencia, cancelar);
    s.datos.shrink_to_fit();
    s.calcularPicos();
    return !cancelar.load();
}

bool leerSonido(const std::string &ruta, Sonido &salida, std::string &error, const std::atomic<bool> &cancelar)
{
    unsigned char c[12] = {};
    FILE *f = std::fopen(ruta.c_str(), "rb");
    if (!f) {
        error = "No se pudo abrir " + ruta;
        return false;
    }
    const size_t leidos = std::fread(c, 1, sizeof c, f);
    std::fclose(f);

    if (leidos == sizeof c && (!std::memcmp(c, "RIFF", 4) || !std::memcmp(c, "RF64", 4))) {
        drwav w;
        if (drwav_init_file(&w, ruta.c_str(), nullptr)) {
            const bool ok = leerTodo([&](int16_t *d, size_t n) { return drwav_read_pcm_frames_s16(&w, n, d); },
                                     int(w.channels), int(w.sampleRate), salida, error, cancelar);
            drwav_uninit(&w);
            return ok;
        }
    } else if (!std::memcmp(c, "OggS", 4) && tipoOgg(ruta) == TipoOgg::Vorbis) {
        if (stb_vorbis *w = stb_vorbis_open_filename(ruta.c_str(), nullptr, nullptr)) {
            const stb_vorbis_info i = stb_vorbis_get_info(w);
            const bool ok = leerTodo([&](int16_t *d, size_t n) {
                                         return stb_vorbis_get_samples_short_interleaved(w, i.channels, d, int(n) * i.channels);
                                     }, i.channels, int(i.sample_rate), salida, error, cancelar);
            stb_vorbis_close(w);
            return ok;
        }
    } else if (!std::memcmp(c, "OggS", 4) && tipoOgg(ruta) == TipoOgg::Opus) {
        LectorOpus w;
        if (w.abrir(ruta))
            return leerTodo([&](int16_t *d, size_t n) { return w.leer(d, n); },
                            w.canales(), LectorOpus::kFrecuencia, salida, error, cancelar);
    } else if (!std::memcmp(c, "fLaC", 4) || (!std::memcmp(c, "OggS", 4) && tipoOgg(ruta) == TipoOgg::Flac)) {
        if (drflac *w = drflac_open_file(ruta.c_str(), nullptr)) {
            const bool ok = leerTodo([&](int16_t *d, size_t n) { return drflac_read_pcm_frames_s16(w, n, d); },
                                     int(w->channels), int(w->sampleRate), salida, error, cancelar);
            drflac_close(w);
            return ok;
        }
    } else if (std::memcmp(c, "OggS", 4) && std::memcmp(c + 4, "ftyp", 4)) {
        drmp3 w;
        if (drmp3_init_file(&w, ruta.c_str(), nullptr)) {
            const bool ok = leerTodo([&](int16_t *d, size_t n) { return drmp3_read_pcm_frames_s16(&w, n, d); },
                                     int(w.channels), int(w.sampleRate), salida, error, cancelar);
            drmp3_uninit(&w);
            return ok;
        }
    }
    error = "Formato de audio no reconocido: se pueden usar mp3, wav, ogg y flac";
    return false;
}

// ---------- WAV ----------

static void poner(unsigned char *p, uint32_t valor, int bytes)
{
    for (int i = 0; i < bytes; ++i)
        p[i] = (valor >> (8 * i)) & 0xff;
}

bool EscritorWav::cabecera()
{
    unsigned char c[44];
    std::memcpy(c, "RIFF", 4);
    poner(c + 4, 36 + m_bytes, 4);
    std::memcpy(c + 8, "WAVEfmt ", 8);
    poner(c + 16, 16, 4);
    poner(c + 20, 1, 2);
    poner(c + 22, uint32_t(m_canales), 2);
    poner(c + 24, uint32_t(m_frecuencia), 4);
    poner(c + 28, uint32_t(m_frecuencia * m_canales * 2), 4);
    poner(c + 32, uint32_t(m_canales * 2), 2);
    poner(c + 34, 16, 2);
    std::memcpy(c + 36, "data", 4);
    poner(c + 40, m_bytes, 4);
    return std::fwrite(c, 1, sizeof c, static_cast<FILE *>(m_archivo)) == sizeof c;
}

bool EscritorWav::abrir(const std::string &ruta, int canales, int frecuencia)
{
    cerrar();
    m_canales = canales;
    m_frecuencia = frecuencia;
    m_bytes = 0;
    m_archivo = std::fopen(ruta.c_str(), "wb");
    m_bien = m_archivo && cabecera();
    return m_bien;
}

bool EscritorWav::escribir(const int16_t *datos, size_t muestras)
{
    if (m_bien && std::fwrite(datos, 2, muestras, static_cast<FILE *>(m_archivo)) != muestras)
        m_bien = false;
    m_bytes += uint32_t(muestras * 2);
    return m_bien;
}

bool EscritorWav::cerrar()
{
    FILE *f = static_cast<FILE *>(m_archivo);
    if (!f)
        return m_bien;
    const bool completa = std::fseek(f, 0, SEEK_SET) == 0 && cabecera();
    m_archivo = nullptr;
    const bool cerrado = std::fclose(f) == 0;
    m_bien = m_bien && completa && cerrado;
    return m_bien;
}
