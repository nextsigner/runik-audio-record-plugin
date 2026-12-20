#include "mp3.h"

#include <algorithm>
#include <cstdio>

#include "../shine/shine.h"

static FILE *archivo(void *f) { return static_cast<FILE *>(f); }
static shine_t codificador(void *s) { return static_cast<shine_t>(s); }

EscritorMp3::~EscritorMp3() { cerrar(); }

bool EscritorMp3::abrir(const std::string &ruta, int canales, int frecuencia, int kbps)
{
    cerrar();
    m_bien = true;
    m_canales = canales == 2 ? 2 : 1;
    m_cuadros = 0;
    m_espera.clear();
    if (shine_check_config(frecuencia, kbps) < 0)
        return false;
    shine_config_t c;
    shine_set_config_mpeg_defaults(&c.mpeg);
    c.wave.channels = m_canales;
    c.wave.samplerate = frecuencia;
    c.mpeg.mode = m_canales == 2 ? SHINE_JOINT_STEREO : SHINE_MONO;
    c.mpeg.bitrate = kbps;
    m_shine = shine_initialise(&c);
    if (!m_shine)
        return false;
    m_porPasada = shine_samples_per_pass(codificador(m_shine));
    m_archivo = std::fopen(ruta.c_str(), "wb");
    if (!m_archivo) {
        shine_close(codificador(m_shine));
        m_shine = nullptr;
        return false;
    }
    // Lugar para el cuadro de información: se completa al cerrar
    const unsigned char *d = shine_info_frame(codificador(m_shine), nullptr, 0, &m_info);
    return guardar(d, m_info);
}

bool EscritorMp3::guardar(const unsigned char *d, int n)
{
    if (n > 0 && std::fwrite(d, 1, size_t(n), archivo(m_archivo)) != size_t(n))
        m_bien = false;
    return m_bien;
}

bool EscritorMp3::pasada(bool ultima)
{
    const size_t completa = size_t(m_porPasada) * m_canales;
    size_t usado = 0;
    while (m_bien && (m_espera.size() - usado >= completa || (ultima && m_espera.size() > usado))) {
        std::vector<int16_t> trozo(completa, 0);       // la última va con ceros al final
        const size_t n = std::min(completa, m_espera.size() - usado);
        std::copy(m_espera.begin() + long(usado), m_espera.begin() + long(usado + n), trozo.begin());
        usado += n;
        int escritos = 0;
        const unsigned char *d = shine_encode_buffer_interleaved(codificador(m_shine), trozo.data(), &escritos);
        guardar(d, escritos);
    }
    m_espera.erase(m_espera.begin(), m_espera.begin() + long(usado));
    return m_bien;
}

bool EscritorMp3::escribir(const int16_t *datos, size_t cuadros)
{
    if (!m_archivo)
        return false;
    m_espera.insert(m_espera.end(), datos, datos + cuadros * size_t(m_canales));
    m_cuadros += long(cuadros);
    return pasada(false);
}

bool EscritorMp3::cerrar()
{
    if (!m_archivo)
        return m_bien;
    pasada(true);
    int n = 0;
    const unsigned char *d = shine_flush(codificador(m_shine), &n);
    guardar(d, n);
    // Ahora sí, con la duración
    d = shine_info_frame(codificador(m_shine), nullptr, m_cuadros, &n);
    if (n != m_info || std::fseek(archivo(m_archivo), 0, SEEK_SET) != 0)
        m_bien = false;
    else
        guardar(d, n);
    if (std::fclose(archivo(m_archivo)) != 0)
        m_bien = false;
    m_archivo = nullptr;
    shine_close(codificador(m_shine));
    m_shine = nullptr;
    return m_bien;
}
