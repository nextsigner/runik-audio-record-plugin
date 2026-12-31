#ifndef MEZCLADOR_H
#define MEZCLADOR_H

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "colchon.h"
#include "sonido.h"

// Todo lo que suena. No se modifica: para cambiar algo se arma otra y se reemplaza,
// así el hilo del audio nunca espera.
struct Escena
{
    struct Pista {
        int id = 0;
        std::shared_ptr<const Sonido> sonido;
        int64_t inicio = 0;        // cuadro del proyecto donde empieza (puede ser negativo)
        // Solo suena esta parte del sonido, en cuadros desde su comienzo. -1 = hasta el final
        int64_t corteDesde = 0;
        int64_t corteHasta = -1;
        float volumen = 1;
        bool callada = false;

        int64_t desde() const { return sonido ? std::clamp<int64_t>(corteDesde, 0, sonido->cuadros()) : 0; }
        int64_t hasta() const
        {
            if (!sonido)
                return 0;
            return corteHasta < 0 ? sonido->cuadros() : std::clamp(corteHasta, desde(), sonido->cuadros());
        }
    };
    std::vector<Pista> pistas;

    int64_t fin() const;
    // Suma las pistas en "salida" (estéreo, de -1 a 1)
    void mezclar(int64_t desde, float *salida, int cuadros) const;
};

// Reproduce una Escena y graba el micrófono al mismo tiempo, con AAudio.
// Las posiciones son cuadros de Sonido::kFrecuencia. Los métodos se llaman desde un solo hilo.
class Mezclador
{
public:
    struct Toma {
        std::vector<int16_t> datos;   // mono. El primero corresponde a la posición "inicio"
        int64_t inicio = 0;
        bool medida = false;          // se pudo medir el retraso del equipo
        int64_t retraso = 0;          // cuadros que se corrigieron
    };

    Mezclador();
    ~Mezclador() { parar(); }
    Mezclador(const Mezclador &) = delete;
    Mezclador &operator=(const Mezclador &) = delete;

    void ponerEscena(std::shared_ptr<const Escena> escena);
    bool reproducir(int64_t desde);
    // Reproduce y graba. "ajuste": cuadros extra que se adelanta lo grabado.
    bool grabar(int64_t desde, int64_t ajuste);
    void parar();                     // corta el sonido y la grabación
    // Monitor: lo que entra por el micrófono sale por los auriculares, con este volumen (0 a 4).
    // Con el monitor prendido, reproducir() también abre el micrófono, y escucharSolo() lo deja
    // sonando sin reproducir nada.
    void ponerMonitor(bool si, float volumen) { m_monitor.store(si); m_volMonitor.store(volumen); }
    bool escucharSolo();
    bool soloMonitor() const { return m_soloMonitor.load(); }
    Toma sacarToma();                 // lo grabado, después de parar()
    void ir(int64_t posicion) { m_ir.store(posicion); }
    int64_t posicion() const { const int64_t i = m_ir.load(); return i >= 0 ? i : m_posicion.load(); }

    // Salida de audio de Android (AudioDeviceInfo.getId). 0 = la que elija Android.
    // Vale desde la próxima vez que se abre la salida.
    void ponerDispositivo(int id) { m_dispositivo = id; }
    int dispositivo() const { return m_dispositivo; }
    int dispositivoReal() const { return m_real; }   // por donde sale de verdad (0 = no se sabe)

    // Micrófono (AudioDeviceInfo.getId). 0 = el que elija Android.
    // Vale desde la próxima vez que se abre el micrófono.
    void ponerMicrofono(int id) { m_microfono = id; }
    int microfono() const { return m_microfono; }
    int microfonoReal() const { return m_entrada ? m_microfonoReal : 0; }   // el que se abrió de verdad (0 = no se sabe)

    bool sonando() const { return m_salida != nullptr; }
    bool grabando() const { return m_grabando; }
    bool llegoAlFin() const { return m_alFin.load(); }
    bool perdida() const { return m_perdida.load(); }        // se cortó la salida
    bool cortada() const { return m_cortada.load(); }        // se cortó el micrófono
    int64_t grabados() const { return m_grabados.load(); }
    float nivel() { return float(m_pico.exchange(0)) / 32768.0f; }
    const std::string &error() const { return m_error; }

    // Uso interno (los llama AAudio)
    void generar(float *salida, int cuadros);
    void avisarPerdida() { m_perdida.store(true); }

private:
    bool abrirSalida();
    bool abrirSalida(int dispositivo);
    bool abrirEntrada();
    bool abrirEntrada(int microfono);
    bool empezarEntrada();            // abre el micrófono y el hilo que lo lee
    void leerMicrofono();
    void medirRetraso();

    std::mutex m_candado;                          // solo para m_nueva
    std::shared_ptr<const Escena> m_nueva;         // la última puesta
    std::shared_ptr<const Escena> m_escena;        // la que usa el hilo del audio
    std::vector<std::shared_ptr<const Escena>> m_viejas;   // se borran fuera del hilo del audio

    void *m_salida = nullptr;
    void *m_entrada = nullptr;
    std::thread m_hilo;
    std::string m_error;
    int m_dispositivo = 0;
    int m_real = 0;
    int m_microfono = 0;
    int m_microfonoReal = 0;
    bool m_grabando = false;
    std::atomic<int64_t> m_posicion{0};
    std::atomic<int64_t> m_ir{-1};
    std::atomic<bool> m_sinFin{false};             // al grabar sigue aunque terminen las pistas
    std::atomic<bool> m_alFin{false};
    std::atomic<bool> m_perdida{false};
    std::atomic<bool> m_seguir{false};
    std::atomic<bool> m_cortada{false};
    std::atomic<int64_t> m_grabados{0};
    std::atomic<int> m_pico{0};

    // Monitor: el hilo del micrófono escribe, el del audio lee (sin candados)
    std::atomic<bool> m_monitor{false};
    std::atomic<float> m_volMonitor{1};
    std::atomic<bool> m_tomando{false};            // lo leído va a la grabación
    std::atomic<bool> m_soloMonitor{false};        // salida abierta solo para el monitor
    static constexpr size_t kAnillo = 1 << 14;
    std::vector<int16_t> m_anillo = std::vector<int16_t>(kAnillo, 0);
    std::atomic<size_t> m_escrito{0};
    std::atomic<size_t> m_leido{0};
    // El de un celular por USB (Runik Linux) entrega de a tandas: 40 ms de reserva. Los demás, 5 ms
    int reservaMonitor() const { return Sonido::kFrecuencia / (m_porUsb.load() ? 25 : 200); }
    std::atomic<bool> m_porUsb{false};
    std::atomic<int> m_colchonInicial{-1};         // no negativo: empezar de nuevo con esa reserva
    Colchon m_colchon;

    // Grabación
    std::vector<int16_t> m_toma;
    std::vector<int64_t> m_medidas;                // posición relativa de la primera muestra
    int64_t m_desde = 0;
    int64_t m_ajuste = 0;
    int64_t m_primero = -1;                        // número de cuadro de la primera muestra leída
};

#endif // MEZCLADOR_H
