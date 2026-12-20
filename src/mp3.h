#ifndef MP3_H
#define MP3_H

#include <cstdint>
#include <string>
#include <vector>

// Archivo MP3 escrito por partes, con shine (carpeta shine/, LGPL 2).
// Lleva al principio el cuadro de información (Xing/LAME): duración exacta y
// sin silencio de más al comienzo ni al final.
class EscritorMp3
{
public:
    ~EscritorMp3();
    bool abrir(const std::string &ruta, int canales, int frecuencia, int kbps = 192);
    // "cuadros" muestras por canal, intercaladas si son 2 canales
    bool escribir(const int16_t *datos, size_t cuadros);
    bool cerrar();                    // false si algo no se pudo escribir

private:
    bool pasada(bool ultima);
    bool guardar(const unsigned char *d, int n);
    void *m_archivo = nullptr;
    void *m_shine = nullptr;
    int m_canales = 1;
    int m_porPasada = 1152;
    std::vector<int16_t> m_espera;    // lo que todavía no completa una pasada
    long m_cuadros = 0;
    int m_info = 0;                   // bytes del cuadro de información
    bool m_bien = true;
};

#endif // MP3_H
