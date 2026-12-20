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
    // "etiquetas": un ID3 ya armado (ver etiquetaId3), que va al principio del archivo
    bool abrir(const std::string &ruta, int canales, int frecuencia, int kbps = 192,
               const std::vector<unsigned char> &etiquetas = {});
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
    int m_info = 0;
    long m_inicio = 0;                // dónde empieza el audio (después del ID3)                   // bytes del cuadro de información
    bool m_bien = true;
};

// ID3v2.3 con los datos que no estén vacíos: autor, titulo, numero, album, genero, comentario (UTF-8)
struct DatosMp3 { std::string autor, titulo, numero, album, genero, comentario; };
std::vector<unsigned char> etiquetaId3(const DatosMp3 &d);

#endif // MP3_H
