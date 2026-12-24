#ifndef OGG_H
#define OGG_H

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

struct OpusDecoder;

// Qué hay adentro de un archivo .ogg
enum class TipoOgg { Vorbis, Opus, Flac, Otro };
TipoOgg tipoOgg(const std::string &ruta);

// Lee un Ogg Opus (los audios de WhatsApp, por ejemplo) como 16 bits a 48000 Hz.
class LectorOpus
{
public:
    static constexpr int kFrecuencia = 48000;

    LectorOpus() = default;
    ~LectorOpus();
    LectorOpus(const LectorOpus &) = delete;
    LectorOpus &operator=(const LectorOpus &) = delete;

    bool abrir(const std::string &ruta);
    int canales() const { return m_canales; }
    size_t leer(int16_t *destino, size_t cuadros);    // 0 = se terminó

private:
    bool pagina();                                    // lee la página siguiente de este audio
    bool paquete(std::vector<unsigned char> &p);
    bool decodificar();

    FILE *m_archivo = nullptr;
    OpusDecoder *m_opus = nullptr;
    int m_canales = 0;

    // Página actual
    bool m_empezado = false;
    uint32_t m_serie = 0;
    unsigned char m_tramos[255] = {};
    int m_cantTramos = 0;
    int m_tramo = 0;
    std::vector<unsigned char> m_cuerpo;
    size_t m_lugar = 0;
    int64_t m_granulo = -1;
    bool m_continua = false;
    bool m_ultima = false;

    // Audio decodificado que todavía no se entregó
    std::vector<int16_t> m_pcm;
    size_t m_desde = 0, m_hasta = 0;                  // en cuadros
    int64_t m_decodificados = 0;
    int64_t m_saltar = 0;                             // lo que falta descartar del comienzo
};

#endif // OGG_H
