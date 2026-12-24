#include "ogg.h"

#include <algorithm>
#include <cstring>

#include <opus.h>

// ---------- Contenedor Ogg ----------

static uint32_t le32(const unsigned char *p)
{
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

TipoOgg tipoOgg(const std::string &ruta)
{
    unsigned char c[4096];
    FILE *f = std::fopen(ruta.c_str(), "rb");
    if (!f)
        return TipoOgg::Otro;
    const size_t n = std::fread(c, 1, sizeof c, f);
    std::fclose(f);
    // Las primeras páginas dicen, una por cada audio o video, de qué son
    size_t i = 0;
    while (i + 27 <= n && !std::memcmp(c + i, "OggS", 4)) {
        const size_t tramos = c[i + 26];
        const size_t cuerpo = i + 27 + tramos;
        if (cuerpo + 8 > n)
            break;
        if (!std::memcmp(c + cuerpo, "\x01vorbis", 7))
            return TipoOgg::Vorbis;
        if (!std::memcmp(c + cuerpo, "OpusHead", 8))
            return TipoOgg::Opus;
        if (!std::memcmp(c + cuerpo, "\x7f" "FLAC", 5))
            return TipoOgg::Flac;
        size_t largo = 0;
        for (size_t t = 0; t < tramos; ++t)
            largo += c[i + 27 + t];
        i = cuerpo + largo;
    }
    return TipoOgg::Otro;
}

// ---------- Opus ----------

LectorOpus::~LectorOpus()
{
    if (m_opus)
        opus_decoder_destroy(m_opus);
    if (m_archivo)
        std::fclose(m_archivo);
}

bool LectorOpus::pagina()
{
    unsigned char c[27];
    for (;;) {
        // Busca "OggS": si hay una parte dañada, sigue en la página siguiente
        size_t hay = 0;
        while (hay < 4) {
            const int b = std::fgetc(m_archivo);
            if (b == EOF)
                return false;
            if (b == "OggS"[hay])
                c[hay++] = static_cast<unsigned char>(b);
            else
                hay = b == 'O' ? 1 : 0;
        }
        if (std::fread(c + 4, 1, 23, m_archivo) != 23)
            return false;
        unsigned char tramos[255];
        const int cantidad = c[26];
        if (std::fread(tramos, 1, size_t(cantidad), m_archivo) != size_t(cantidad))
            return false;
        size_t largo = 0;
        for (int i = 0; i < cantidad; ++i)
            largo += tramos[i];
        std::vector<unsigned char> cuerpo(largo);
        if (largo > 0 && std::fread(cuerpo.data(), 1, largo, m_archivo) != largo)
            return false;                             // archivo cortado: hasta acá llega

        const uint32_t serie = le32(c + 14);
        if (!m_empezado) {
            if (largo < 19 || std::memcmp(cuerpo.data(), "OpusHead", 8))
                continue;                             // es de otra cosa (una portada, un video)
            m_empezado = true;
            m_serie = serie;
        } else if (serie != m_serie) {
            continue;
        }
        std::memcpy(m_tramos, tramos, size_t(cantidad));
        m_cantTramos = cantidad;
        m_tramo = 0;
        m_cuerpo.swap(cuerpo);
        m_lugar = 0;
        m_continua = c[5] & 1;
        m_ultima = c[5] & 4;
        m_granulo = int64_t(uint64_t(le32(c + 6)) | uint64_t(le32(c + 10)) << 32);
        return true;
    }
}

bool LectorOpus::paquete(std::vector<unsigned char> &p)
{
    p.clear();
    bool abierto = false;
    for (;;) {
        if (m_tramo >= m_cantTramos) {
            if (m_ultima || !pagina())
                return false;
            if (abierto && !m_continua) {             // se perdió el final de ese paquete
                p.clear();
                abierto = false;
            } else if (!abierto && m_continua) {      // se perdió el comienzo: se saltea
                while (m_tramo < m_cantTramos) {
                    const unsigned char t = m_tramos[m_tramo++];
                    m_lugar += t;
                    if (t < 255)
                        break;
                }
            }
            continue;
        }
        const unsigned char t = m_tramos[m_tramo++];
        p.insert(p.end(), m_cuerpo.begin() + ptrdiff_t(m_lugar), m_cuerpo.begin() + ptrdiff_t(m_lugar + t));
        m_lugar += t;
        abierto = true;
        if (t < 255)
            return true;
    }
}

bool LectorOpus::abrir(const std::string &ruta)
{
    m_archivo = std::fopen(ruta.c_str(), "rb");
    std::vector<unsigned char> p;
    if (!m_archivo || !paquete(p) || p.size() < 19 || std::memcmp(p.data(), "OpusHead", 8))
        return false;
    // Mono o estéreo; no los de 5.1
    if ((p[8] & 0xf0) != 0 || p[9] < 1 || p[9] > 2)
        return false;
    if (p[18] != 0 && (p.size() < 21 || p[19] != 1))
        return false;
    m_canales = p[9];
    m_saltar = p[10] | p[11] << 8;
    const int ganancia = int16_t(uint16_t(p[16] | p[17] << 8));
    int e = 0;
    m_opus = opus_decoder_create(kFrecuencia, m_canales, &e);
    if (!m_opus || e != OPUS_OK)
        return false;
    opus_decoder_ctl(m_opus, OPUS_SET_GAIN(ganancia));
    m_pcm.resize(size_t(5760 * m_canales));           // un paquete dura como mucho 120 ms
    return paquete(p);                                // OpusTags: autor, título…
}

bool LectorOpus::decodificar()
{
    std::vector<unsigned char> p;
    while (paquete(p)) {
        if (p.empty())
            continue;
        const int n = opus_decode(m_opus, p.data(), opus_int32(p.size()), m_pcm.data(), 5760, 0);
        if (n <= 0)
            continue;                                 // paquete dañado
        const int64_t antes = m_decodificados;
        m_decodificados += n;
        int64_t hasta = n;
        // La última página dice dónde termina de verdad
        if (m_ultima && m_granulo >= 0)
            hasta = std::clamp<int64_t>(m_granulo - antes, 0, n);
        const int64_t desde = std::min(m_saltar, hasta);
        m_saltar -= std::min<int64_t>(m_saltar, n);
        if (desde >= hasta)
            continue;
        m_desde = size_t(desde);
        m_hasta = size_t(hasta);
        return true;
    }
    return false;
}

size_t LectorOpus::leer(int16_t *destino, size_t cuadros)
{
    size_t van = 0;
    const size_t c = size_t(m_canales);
    while (van < cuadros) {
        if (m_desde >= m_hasta && !decodificar())
            break;
        const size_t n = std::min(cuadros - van, m_hasta - m_desde);
        std::memcpy(destino + van * c, m_pcm.data() + m_desde * c, n * c * sizeof(int16_t));
        m_desde += n;
        van += n;
    }
    return van;
}
