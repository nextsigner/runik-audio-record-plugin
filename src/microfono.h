#ifndef MICROFONO_H
#define MICROFONO_H

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <thread>

// Graba el micrófono en un archivo WAV (mono, 16 bits).
// En Android usa AAudio: un hilo propio lee el micrófono y escribe el archivo,
// así la grabación no se corta aunque la app QML esté ocupada.
// En otros sistemas no hay entrada de audio.
class Microfono
{
public:
    Microfono() = default;
    ~Microfono() { terminar(); }
    Microfono(const Microfono &) = delete;
    Microfono &operator=(const Microfono &) = delete;

    // Abre el micrófono, crea el archivo (si existe, lo reemplaza) y empieza.
    bool empezar(const std::string &ruta);
    // Termina y cierra el archivo. Devuelve true si quedó algo grabado.
    bool terminar();

    // La grabación terminó sola (ej.: sin espacio). Falta llamar a terminar()
    bool cortada() const { return m_cortada.load(); }
    // Por qué no empezó o por qué se cortó. Leerlo después de empezar() o terminar()
    const std::string &error() const { return m_error; }
    int64_t milisegundos() const { return m_cuadros.load() * 1000 / m_frecuencia; }
    // Volumen más alto desde la última consulta, de 0 a 1
    float nivel() { return m_pico.exchange(0) / 32768.0f; }

private:
    bool abrirFlujo(int frecuencia);
    void cerrarFlujo();
    void grabar();                      // hilo de grabación
    bool escribirCabecera();

    void *m_flujo = nullptr;
    FILE *m_archivo = nullptr;
    std::string m_error;
    std::thread m_hilo;
    int m_frecuencia = 44100;
    std::atomic<bool> m_seguir{false};
    std::atomic<bool> m_cortada{false};
    std::atomic<int64_t> m_cuadros{0};
    std::atomic<int> m_pico{0};
};

#endif // MICROFONO_H
