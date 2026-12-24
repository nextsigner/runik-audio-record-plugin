#ifndef SONIDO_H
#define SONIDO_H

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

// Un audio completo en memoria, ya convertido a kFrecuencia.
struct Sonido
{
    static constexpr int kFrecuencia = 48000;
    static constexpr int kPorPico = 480;      // un pico cada 10 ms, para dibujar la onda
    static constexpr int kMaximoMinutos = 20; // tope, para no quedarse sin memoria

    int canales = 1;                  // 1 o 2
    std::vector<int16_t> datos;       // intercalados si son 2 canales
    std::vector<int16_t> picos;

    int64_t cuadros() const { return int64_t(datos.size()) / canales; }
    void calcularPicos();
};

// Lee un archivo mp3, wav, ogg (Vorbis u Opus) o flac. "cancelar" permite cortar desde otro hilo.
bool leerSonido(const std::string &ruta, Sonido &salida, std::string &error,
                const std::atomic<bool> &cancelar);

// Archivo WAV de 16 bits, escrito por partes
class EscritorWav
{
public:
    ~EscritorWav() { cerrar(); }
    bool abrir(const std::string &ruta, int canales, int frecuencia);
    bool escribir(const int16_t *datos, size_t muestras);
    bool cerrar();                    // false si algo no se pudo escribir

private:
    bool cabecera();
    void *m_archivo = nullptr;
    int m_canales = 1;
    int m_frecuencia = 0;
    uint32_t m_bytes = 0;
    bool m_bien = true;
};

#endif // SONIDO_H
