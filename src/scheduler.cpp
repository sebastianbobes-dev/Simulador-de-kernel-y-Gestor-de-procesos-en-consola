#include "../include/scheduler.h"
#include "../include/pcb.h"
#include "../include/cola.h"
#include "../include/mmu.h"
#include <vector>
#include <string>
#include <atomic>
#include <chrono>
#include <thread>
#include <deque>
#include <algorithm>

using namespace std;

namespace KernelSim {

extern ProcesoCola globalCola;

// Estado global de ejecución del sistema y del motor
atomic<bool> systemRunning(true);
atomic<bool> engineActive(false);

// Métricas y reloj discreto del sistema
int clockTicks = 0;
int cpuBusyTicks = 0;
vector<string> ganttLog;

// Configuración interna del planificador
static Algorithm currentAlgorithm = Algorithm::RR;
static int rrQuantum = 2;
static atomic<int> tickDelayMs(1000);

// Estado interno del ciclo de ejecución actual
static int currentQuantumUsed = 0;
static int activePID = -1;
static string currentSegmentLabel = "";
static int currentSegmentStart = 0;

void setAlgoritmo(Algorithm algo, int quantum) {
    globalCola.lockCola();
    currentAlgorithm = algo;
    if (algo == Algorithm::RR) {
        rrQuantum = (quantum > 0) ? quantum : 2;
        currentQuantumUsed = 0;
    }
    globalCola.unlockCola();
}

void setSpeed(int ms_per_tick) {
    if (ms_per_tick >= 50 && ms_per_tick <= 5000) {
        tickDelayMs.store(ms_per_tick);
    }
}

void startSimulacion() {
    engineActive.store(true);
}

void pauseSimulacion() {
    engineActive.store(false);
}

static void closeCurrentGanttSegment(int endTick) {
    if (!currentSegmentLabel.empty() && endTick > currentSegmentStart) {
        string entry = "[" + to_string(currentSegmentStart) + "-" +
                       to_string(endTick) + "s: " + currentSegmentLabel + "]";
        ganttLog.push_back(entry);
        currentSegmentLabel = "";
    }
}

static void updateGanttLabel(const string& label, int currentTick) {
    if (label != currentSegmentLabel) {
        closeCurrentGanttSegment(currentTick);
        currentSegmentLabel = label;
        currentSegmentStart = currentTick;
    }
}

static PCB* findPCB(const vector<PCB*>& all, int pid) {
    for (PCB* p : all) {
        if (p && p->pid == pid) return p;
    }
    return nullptr;
}

static PCB* selectNextSRTF(const vector<PCB*>& all) {
    PCB* best = nullptr;
    for (PCB* p : all) {
        if (!p) continue;
        if ((p->state == ProcessState::READY || p->state == ProcessState::RUNNING) &&
            p->remaining_burst > 0) {
            if (!best ||
                p->remaining_burst < best->remaining_burst ||
                (p->remaining_burst == best->remaining_burst && p->arrival_time < best->arrival_time) ||
                (p->remaining_burst == best->remaining_burst && p->arrival_time == best->arrival_time && p->pid < best->pid)) {
                best = p;
            }
        }
    }
    return best;
}

void* runSchedulerThread(void* arg) {
    (void)arg;
    deque<int> rrQueue;

    while (systemRunning.load()) {
        if (!engineActive.load()) {
            this_thread::sleep_for(chrono::milliseconds(100));
            continue;
        }

        // Retardo real equivalente a 1 tick de CPU
        this_thread::sleep_for(chrono::milliseconds(tickDelayMs.load()));

        if (!engineActive.load() || !systemRunning.load()) {
            continue;
        }

        globalCola.lockCola();
        vector<PCB*> all = globalCola.getAllProcesosLocked();

        int tickBefore = clockTicks;

        // 1. Admitir procesos cuyo arrival_time ya llegó
        for (PCB* p : all) {
            if (!p) continue;
            if (p->state == ProcessState::NEW && p->arrival_time <= tickBefore) {
                p->state = ProcessState::READY;
                if (find(rrQueue.begin(), rrQueue.end(), p->pid) == rrQueue.end()) {
                    rrQueue.push_back(p->pid);
                }
            }
        }

        // Asegurar que procesos READY estén en rrQueue si se cambió de algoritmo o entraron manualmente
        for (PCB* p : all) {
            if (!p) continue;
            if (p->state == ProcessState::READY &&
                find(rrQueue.begin(), rrQueue.end(), p->pid) == rrQueue.end()) {
                rrQueue.push_back(p->pid);
            }
        }

        PCB* selected = nullptr;

        if (currentAlgorithm == Algorithm::RR) {
            PCB* prev = (activePID != -1) ? findPCB(all, activePID) : nullptr;

            // Si el proceso previo sigue ejecutándose y no agotó su quantum ni terminó
            if (prev && prev->state == ProcessState::RUNNING &&
                prev->remaining_burst > 0 && currentQuantumUsed < rrQuantum) {
                selected = prev;
            } else {
                // Si agotó quantum o se cambió de proceso, devolver a READY al final de la cola (conserva su memoria en MMU)
                if (prev && prev->state == ProcessState::RUNNING && prev->remaining_burst > 0) {
                    prev->state = ProcessState::READY;
                    if (find(rrQueue.begin(), rrQueue.end(), prev->pid) == rrQueue.end()) {
                        rrQueue.push_back(prev->pid);
                    }
                }
                currentQuantumUsed = 0;

                while (!rrQueue.empty()) {
                    int nextId = rrQueue.front();
                    rrQueue.pop_front();
                    PCB* candidate = findPCB(all, nextId);
                    if (candidate && candidate->state == ProcessState::READY && candidate->remaining_burst > 0) {
                        selected = candidate;
                        break;
                    }
                }
            }
        } else { // Algorithm::SRTF (apropiativo)
            PCB* best = selectNextSRTF(all);
            PCB* prev = (activePID != -1) ? findPCB(all, activePID) : nullptr;

            if (prev && prev->state == ProcessState::RUNNING && prev->remaining_burst > 0 && best && best != prev) {
                // Desapropiación inmediata si llega/existe uno con menor ráfaga restante (conserva su memoria en MMU)
                if (best->remaining_burst < prev->remaining_burst) {
                    prev->state = ProcessState::READY;
                    selected = best;
                } else {
                    selected = prev;
                }
            } else {
                selected = best;
            }
        }

        // 2. Ejecutar 1 tick sobre el proceso seleccionado (o registrar IDLE)
        if (selected) {
            if (activePID != -1 && activePID != selected->pid) {
                PCB* oldProc = findPCB(all, activePID);
                if (oldProc && oldProc->state == ProcessState::RUNNING) {
                    oldProc->state = ProcessState::READY;
                }
                currentQuantumUsed = 0;
            }

            selected->state = ProcessState::RUNNING;
            activePID = selected->pid;

            if (!selected->has_started) {
                selected->has_started = true;
                selected->response_time = tickBefore - selected->arrival_time;
                if (selected->response_time < 0) selected->response_time = 0;
            }

            updateGanttLabel(selected->name, tickBefore);

            // Consulta síncrona a la MMU antes de descontar la ráfaga del tick actual
            int stepIndex = selected->burst_time - selected->remaining_burst;
            ProcessMemoryInfo memInfo;
            if (globalMMU.getProcessMemorySnapshot(selected->pid, memInfo) &&
                stepIndex >= 0 && stepIndex < static_cast<int>(memInfo.ref_string.size())) {
                int requestedPage = memInfo.ref_string[stepIndex];
                MemoryEvent memEvent;
                globalMMU.accessPage(selected->pid, requestedPage, tickBefore, memEvent);
            }

            selected->remaining_burst -= 1;
            currentQuantumUsed += 1;
            cpuBusyTicks += 1;

            // Acumular waiting_time a los demás procesos listos que ya llegaron
            for (PCB* p : all) {
                if (!p || p == selected) continue;
                if (p->state == ProcessState::READY && p->arrival_time <= tickBefore) {
                    p->waiting_time += 1;
                }
            }

            clockTicks += 1;
            int tickAfter = clockTicks;

            // Verificar finalización del proceso
            if (selected->remaining_burst <= 0) {
                selected->remaining_burst = 0;
                selected->state = ProcessState::TERMINATED;
                selected->turnaround_time = tickAfter - selected->arrival_time;
                if (selected->turnaround_time < 0) selected->turnaround_time = 0;
                globalMMU.releaseProcessMemory(selected->pid);
                closeCurrentGanttSegment(tickAfter);
                activePID = -1;
                currentQuantumUsed = 0;
            } else if (currentAlgorithm == Algorithm::RR && currentQuantumUsed >= rrQuantum) {
                closeCurrentGanttSegment(tickAfter);
                // Fin de quantum: vuelve a READY conservando tabla de páginas y marcos asignados
                selected->state = ProcessState::READY;
                if (find(rrQueue.begin(), rrQueue.end(), selected->pid) == rrQueue.end()) {
                    rrQueue.push_back(selected->pid);
                }
                activePID = -1;
                currentQuantumUsed = 0;
            }
        } else {
            // CPU en reposo (IDLE)
            activePID = -1;
            currentQuantumUsed = 0;
            updateGanttLabel("IDLE", tickBefore);

            for (PCB* p : all) {
                if (!p) continue;
                if (p->state == ProcessState::READY && p->arrival_time <= tickBefore) {
                    p->waiting_time += 1;
                }
            }

            clockTicks += 1;
            closeCurrentGanttSegment(clockTicks);
        }

        globalCola.unlockCola();
    }

    // Cerrar cualquier segmento abierto de Gantt al salir
    globalCola.lockCola();
    closeCurrentGanttSegment(clockTicks);
    globalCola.unlockCola();

    return nullptr;
}

} // namespace KernelSim