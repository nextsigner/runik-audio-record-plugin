#include "mp3.h"

#include <algorithm>
#include <cstdio>

#include "../shine/shine.h"

static FILE *archivo(void *f) { return static_cast<FILE *>(f); }
static shine_t codificador(void *s) { return static_cast<shine_t>(s); }

EscritorMp3::~EscritorMp3() { cerrar(); }

// ---------- ID3v2.3 ----------
// Texto en UTF-16 con BOM: lo leen bien Android, Windows, WhatsApp y los reproductores comunes
static void utf16(std::vector<unsigned char> &o, const std::string &s)
{
    o.push_back(0xFF); o.push_back(0xFE);
    for (size_t i = 0; i < s.size();) {
        unsigned c = (unsigned char)s[i];
        unsigned cp; int n;
        if (c < 0x80) { cp = c; n = 1; }
        else if ((c >> 5) == 6) { cp = c & 0x1F; n = 2; }
        else if ((c >> 4) == 14) { cp = c & 0x0F; n = 3; }
        else { cp = c & 0x07; n = 4; }
        for (int k = 1; k < n && i + size_t(k) < s.size(); ++k)
            cp = (cp << 6) | ((unsigned char)s[i + size_t(k)] & 0x3F);
        i += size_t(n);
        if (cp >= 0x10000) {
            cp -= 0x10000;
            const unsigned a = 0xD800 + (cp >> 10), b = 0xDC00 + (cp & 0x3FF);
            o.push_back(a & 0xFF); o.push_back(a >> 8); o.push_back(b & 0xFF); o.push_back(b >> 8);
        } else {
            o.push_back(cp & 0xFF); o.push_back((cp >> 8) & 0xFF);
        }
    }
}

static void cuadro(std::vector<unsigned char> &tag, const char *id, const std::vector<unsigned char> &cuerpo)
{
    tag.insert(tag.end(), id, id + 4);
    const size_t n = cuerpo.size();
    tag.push_back((n >> 24) & 0xFF); tag.push_back((n >> 16) & 0xFF); tag.push_back((n >> 8) & 0xFF); tag.push_back(n & 0xFF);
    tag.push_back(0); tag.push_back(0);
    tag.insert(tag.end(), cuerpo.begin(), cuerpo.end());
}

std::vector<unsigned char> etiquetaId3(const DatosMp3 &d)
{
    std::vector<unsigned char> f;
    auto texto = [&f](const char *id, const std::string &v) {
        if (v.empty()) return;
        std::vector<unsigned char> c{1};          // 1 = UTF-16
        utf16(c, v);
        cuadro(f, id, c);
    };
    texto("TIT2", d.titulo);
    texto("TPE1", d.autor);
    texto("TALB", d.album);
    texto("TRCK", d.numero);
    texto("TCON", d.genero);
    if (!d.comentario.empty()) {
        std::vector<unsigned char> c{1, 's', 'p', 'a'};
        utf16(c, std::string());                  // descripción vacía
        c.push_back(0); c.push_back(0);
        utf16(c, d.comentario);
        cuadro(f, "COMM", c);
    }
    if (f.empty())
        return f;
    const size_t n = f.size();
    std::vector<unsigned char> t{'I', 'D', '3', 3, 0, 0,
                                 (unsigned char)((n >> 21) & 0x7F), (unsigned char)((n >> 14) & 0x7F),
                                 (unsigned char)((n >> 7) & 0x7F), (unsigned char)(n & 0x7F)};
    t.insert(t.end(), f.begin(), f.end());
    return t;
}

bool EscritorMp3::abrir(const std::string &ruta, int canales, int frecuencia, int kbps,
                        const std::vector<unsigned char> &etiquetas)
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
    m_inicio = long(etiquetas.size());
    if (!etiquetas.empty() && !guardar(etiquetas.data(), int(etiquetas.size())))
        return false;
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
    if (n != m_info || std::fseek(archivo(m_archivo), m_inicio, SEEK_SET) != 0)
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
