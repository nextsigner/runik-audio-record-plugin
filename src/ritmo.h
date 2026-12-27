#ifndef RITMO_H
#define RITMO_H

#include <atomic>
#include <memory>

#include "sonido.h"

constexpr int kRitmoMaximo = 50;

// Cuántas veces más rápido suena: 0 = 1 (normal), 50 = 1,5 y -50 = 0,5
inline double factorRitmo(int ritmo) { return (100 + ritmo) / 100.0; }

// Cambia la velocidad sin cambiar el tono. Conserva los canales.
// La duración nueva es la de antes / factorRitmo(ritmo). nullptr si se canceló.
std::shared_ptr<Sonido> cambiarRitmo(const Sonido &entrada, int ritmo, const std::atomic<bool> &cancelar);

#endif // RITMO_H
