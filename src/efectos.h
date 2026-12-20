#ifndef EFECTOS_H
#define EFECTOS_H

#include <atomic>
#include <memory>

#include "sonido.h"

// Efectos preparados para voces de canciones. Cada uno va de 0 (apagado) a 5.
struct Efectos
{
    int reverb = 0;        // reverberación: de una pieza chica (1) a una sala grande (5)
    int eq = 0;            // ecualización: saca graves que embarran y suma presencia y aire
    int comp = 0;          // compresión: empareja lo fuerte y lo suave para que la voz se oiga pareja
    int afinacion = 0;     // lleva cada nota a la más cercana: de suave y natural (1) a robótica (5)
    int eses = 0;          // baja las "s" y "ch" que silban
    int puerta = 0;        // calla el ruido de fondo y las respiraciones entre frases
    int doble = 0;         // suma copias levemente corridas: voz más gruesa, en estéreo

    bool nada() const { return reverb <= 0 && eq <= 0 && comp <= 0 && afinacion <= 0 && eses <= 0 && puerta <= 0 && doble <= 0; }
    bool operator==(const Efectos &o) const
    {
        return reverb == o.reverb && eq == o.eq && comp == o.comp && afinacion == o.afinacion
               && eses == o.eses && puerta == o.puerta && doble == o.doble;
    }
    bool operator!=(const Efectos &o) const { return !(*this == o); }
};

// Devuelve el sonido con los efectos (estéreo si hay reverberación, y más largo por la cola).
// nullptr si se canceló.
std::shared_ptr<Sonido> aplicarEfectos(const Sonido &entrada, const Efectos &e, const std::atomic<bool> &cancelar);

#endif // EFECTOS_H
