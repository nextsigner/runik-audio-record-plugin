#ifndef RUNIK_COLCHON_H
#define RUNIK_COLCHON_H

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

// La reserva del monitor. El micrófono entrega de a tandas (el de un celular por USB, 1024 muestras cada 21 ms, y no
// siempre a tiempo) y la salida pide de a poco: sin una reserva, entre tanda y tanda se oye un hueco.
//  - Antes de sonar junta "inicial" muestras. Si igual se vacía, vuelve a juntar y desde ahí guarda más.
//  - El reloj del celular y el de la placa no son iguales: para que la reserva no se agote ni crezca, se lee
//    hasta 0,5 % más rápido o más lento, que no se nota.
// Lo usa solo el hilo del audio. No pide memoria.
class Colchon
{
public:
    static constexpr int kFrecuencia = 48000;

    void reiniciar(int inicial)
    {
        m_inicial = std::max(inicial, 0);
        m_margen = std::max(m_inicial / 4, kFrecuencia / 250);
        m_sonando = false;
        m_volumen = 0;
        m_ultima = 0;
        m_paso = 1;
        empezarVentana();
    }

    // Suma a "salida" (estéreo) "cuadros" muestras de anillo[leido, escrito), con volumen g. Devuelve el nuevo "leido"
    size_t sumar(float *salida, int cuadros, const int16_t *anillo, size_t tamano, size_t leido, size_t escrito, float g)
    {
        size_t hay = escrito - leido;
        if (!m_sonando) {
            if (hay < size_t(m_inicial + cuadros)) {
                apagar(salida, 0, cuadros);
                return leido;
            }
            m_sonando = true;
            m_fraccion = 0;
            leido = escrito - std::min(hay, size_t(m_inicial + cuadros + kFrecuencia / 10));   // una tanda grande se usa entera
            empezarVentana();
        } else if (hay > size_t(m_inicial + kFrecuencia / 5)) {   // se trabó y llegó todo junto: se salta lo viejo
            leido = escrito - size_t(m_inicial + cuadros);
            m_volumen = 0;
            empezarVentana();
        }
        for (int k = 0; k < cuadros; ++k) {
            if (escrito - leido < 2) {                            // se vació
                m_sonando = false;
                m_inicial = std::min(m_inicial + kFrecuencia / 50, kFrecuencia * 3 / 20);
                m_margen = std::min(m_margen + kFrecuencia / 100, kFrecuencia * 2 / 25);
                apagar(salida, k, cuadros);
                return leido;
            }
            const float a = anillo[leido % tamano], b = anillo[(leido + 1) % tamano];
            m_volumen = std::min(1.0f, m_volumen + 1.0f / kSuave);
            m_ultima = (a + (b - a) * float(m_fraccion)) * g * m_volumen;
            poner(salida, k, m_ultima);
            m_fraccion += m_paso;
            const size_t n = size_t(m_fraccion);
            leido += n;
            m_fraccion -= double(n);
        }
        // Lo menos que quedó en cada segundo dice cuánta reserva sobra o falta
        m_minimo = std::min(m_minimo, int64_t(escrito - leido));
        m_contados += cuadros;
        if (m_contados >= kFrecuencia) {
            const double sobra = double(m_minimo - m_margen) / kFrecuencia;
            m_paso = 1 + std::clamp(sobra * 0.25, -0.005, 0.005);
            empezarVentana();
        }
        return leido;
    }

private:
    static constexpr int kSuave = kFrecuencia / 250;              // 4 ms: para que no haga clic al entrar ni al salir

    void empezarVentana()
    {
        m_minimo = INT64_MAX;
        m_contados = 0;
    }
    static void poner(float *salida, int k, float v)
    {
        salida[k * 2] = std::clamp(salida[k * 2] + v, -1.0f, 1.0f);
        salida[k * 2 + 1] = std::clamp(salida[k * 2 + 1] + v, -1.0f, 1.0f);
    }
    void apagar(float *salida, int desde, int cuadros)
    {
        for (int k = desde; k < cuadros && std::fabs(m_ultima) > 1e-4f; ++k) {
            m_ultima *= 0.97f;
            poner(salida, k, m_ultima);
        }
        m_volumen = 0;
    }

    int m_inicial = 0, m_margen = 0;
    bool m_sonando = false;
    float m_volumen = 0, m_ultima = 0;
    double m_fraccion = 0, m_paso = 1;
    int64_t m_minimo = INT64_MAX;
    int m_contados = 0;
};

#endif // RUNIK_COLCHON_H
