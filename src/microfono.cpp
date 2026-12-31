#include "microfono.h"

#ifdef __linux__   // Android, o Runik Linux con linux/aaudio
#include <aaudio/AAudio.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <vector>

// Tope de un archivo: 2000 MB (más de 6 horas). Un WAV no puede pasar de 4 GB, y en
// los equipos de 32 bits los archivos llegan a 2 GB.
static constexpr int64_t kMaximoCuadros = 2000000000LL / 2;

static AAudioStream *flujo(void *f) { return static_cast<AAudioStream *>(f); }

static void poner(unsigned char *p, uint32_t valor, int bytes)
{
    for (int i = 0; i < bytes; ++i)
        p[i] = (valor >> (8 * i)) & 0xff;
}

// Los 44 bytes del comienzo del WAV, con lo grabado hasta ahora
bool Microfono::escribirCabecera()
{
    const uint32_t datos = uint32_t(m_cuadros.load() * 2);
    unsigned char c[44];
    std::memcpy(c, "RIFF", 4);
    poner(c + 4, 36 + datos, 4);
    std::memcpy(c + 8, "WAVEfmt ", 8);
    poner(c + 16, 16, 4);
    poner(c + 20, 1, 2);                            // PCM
    poner(c + 22, 1, 2);                            // mono
    poner(c + 24, uint32_t(m_frecuencia), 4);
    poner(c + 28, uint32_t(m_frecuencia) * 2, 4);   // bytes por segundo
    poner(c + 32, 2, 2);                            // bytes por cuadro
    poner(c + 34, 16, 2);                           // bits
    std::memcpy(c + 36, "data", 4);
    poner(c + 40, datos, 4);
    return std::fseek(m_archivo, 0, SEEK_SET) == 0
           && std::fwrite(c, 1, sizeof c, m_archivo) == sizeof c
           && std::fseek(m_archivo, 0, SEEK_END) == 0
           && std::fflush(m_archivo) == 0;
}

bool Microfono::abrirFlujo(int frecuencia)
{
    AAudioStreamBuilder *b = nullptr;
    aaudio_result_t r = AAudio_createStreamBuilder(&b);
    if (r != AAUDIO_OK) {
        m_error = AAudio_convertResultToText(r);
        return false;
    }
    AAudioStreamBuilder_setDirection(b, AAUDIO_DIRECTION_INPUT);
    AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
    AAudioStreamBuilder_setChannelCount(b, 1);
    AAudioStreamBuilder_setSharingMode(b, AAUDIO_SHARING_MODE_SHARED);
    AAudioStreamBuilder_setInputPreset(b, AAUDIO_INPUT_PRESET_GENERIC);
    if (frecuencia > 0)
        AAudioStreamBuilder_setSampleRate(b, frecuencia);

    AAudioStream *f = nullptr;
    r = AAudioStreamBuilder_openStream(b, &f);
    AAudioStreamBuilder_delete(b);
    if (r == AAUDIO_OK && f
        && (AAudioStream_getFormat(f) != AAUDIO_FORMAT_PCM_I16 || AAudioStream_getChannelCount(f) != 1))
        r = AAUDIO_ERROR_INVALID_FORMAT;
    if (r == AAUDIO_OK && f)
        r = AAudioStream_requestStart(f);
    if (r != AAUDIO_OK || !f) {
        if (f)
            AAudioStream_close(f);
        m_error = AAudio_convertResultToText(r);
        return false;
    }
    m_flujo = f;
    return true;
}

void Microfono::cerrarFlujo()
{
    if (!m_flujo)
        return;
    AAudioStream_requestStop(flujo(m_flujo));
    AAudioStream_close(flujo(m_flujo));
    m_flujo = nullptr;
}

bool Microfono::empezar(const std::string &ruta)
{
    terminar();
    m_error.clear();
    m_cortada.store(false);
    m_cuadros.store(0);
    m_pico.store(0);

    // Primero el micrófono: si falla, no se toca un archivo que ya exista
    if (!abrirFlujo(44100) && !abrirFlujo(0)) {
        m_error = "No se pudo abrir el micrófono: " + m_error;
        return false;
    }
    m_error.clear();
    m_frecuencia = AAudioStream_getSampleRate(flujo(m_flujo));

    m_archivo = std::fopen(ruta.c_str(), "wb");
    if (!m_archivo || !escribirCabecera()) {
        m_error = "No se pudo crear el archivo " + ruta + ": " + std::strerror(errno);
        if (m_archivo) {
            std::fclose(m_archivo);
            m_archivo = nullptr;
            std::remove(ruta.c_str());
        }
        cerrarFlujo();
        return false;
    }
    m_seguir.store(true);
    m_hilo = std::thread(&Microfono::grabar, this);
    return true;
}

void Microfono::grabar()
{
    std::vector<int16_t> sonido(size_t(m_frecuencia) / 20);   // 50 ms
    int64_t cabecera = 0;    // cuadros que había al guardar la cabecera por última vez
    int reintentos = 0;

    while (m_seguir.load()) {
        const aaudio_result_t n = AAudioStream_read(flujo(m_flujo), sonido.data(),
                                                    int32_t(sonido.size()), 100000000LL);   // 100 ms
        if (n < 0) {
            // Cambió el micrófono (ej.: se conectó un auricular): se abre el nuevo y se sigue
            // en el mismo archivo, que ya tiene una frecuencia fija
            const std::string motivo = AAudio_convertResultToText(n);
            cerrarFlujo();
            bool abierto = false;
            while (!abierto && m_seguir.load() && reintentos < 10) {
                ++reintentos;
                abierto = abrirFlujo(m_frecuencia);
                if (abierto && AAudioStream_getSampleRate(flujo(m_flujo)) != m_frecuencia) {
                    cerrarFlujo();
                    abierto = false;
                }
                if (!abierto)
                    std::this_thread::sleep_for(std::chrono::milliseconds(200));
            }
            if (abierto)
                continue;
            if (m_seguir.load()) {
                m_error = "Se perdió el micrófono: " + motivo;
                m_cortada.store(true);
            }
            break;
        }
        if (n == 0)
            continue;
        reintentos = 0;

        if (std::fwrite(sonido.data(), 2, size_t(n), m_archivo) != size_t(n)) {
            m_error = std::string("No se pudo seguir escribiendo el archivo: ") + std::strerror(errno);
            m_cortada.store(true);
            break;
        }
        int pico = 0;
        for (int i = 0; i < n; ++i)
            pico = std::max(pico, std::abs(int(sonido[size_t(i)])));
        if (pico > m_pico.load())
            m_pico.store(pico);

        const int64_t total = m_cuadros.load() + n;
        m_cuadros.store(total);
        // Cada segundo: si Runik se cierra de golpe, lo grabado se puede escuchar igual
        if (total - cabecera >= m_frecuencia) {
            cabecera = total;
            if (!escribirCabecera()) {
                m_error = std::string("No se pudo seguir escribiendo el archivo: ") + std::strerror(errno);
                m_cortada.store(true);
                break;
            }
        }
        if (total >= kMaximoCuadros) {
            m_error = "La grabación llegó al tamaño máximo";
            m_cortada.store(true);
            break;
        }
    }
    cerrarFlujo();
}

bool Microfono::terminar()
{
    m_seguir.store(false);
    if (m_hilo.joinable())
        m_hilo.join();
    if (!m_archivo)
        return false;
    const bool escrito = escribirCabecera();
    const bool cerrado = std::fclose(m_archivo) == 0;
    m_archivo = nullptr;
    if ((!escrito || !cerrado) && m_error.empty())
        m_error = "No se pudo terminar de escribir el archivo";
    return m_cuadros.load() > 0;
}

#else  // fuera de Android

bool Microfono::empezar(const std::string &)
{
    m_error = "Este plugin solo graba en Android";
    return false;
}

bool Microfono::terminar() { return false; }

#endif
