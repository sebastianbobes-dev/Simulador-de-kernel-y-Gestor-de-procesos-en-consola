#include "../include/hilo_CLI.h"
#include "../include/pcb.h"
#include "../include/cola.h"
#include "../include/scheduler.h"
#include "../include/loader.h"
#include <iostream>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>
#include <cctype>
#include <atomic>

using namespace std;

namespace KernelSim {

// Variables globales compartidas con cola.cpp / scheduler.cpp
extern ProcesoCola globalProcessQueue;
extern int nextPID;
extern atomic<bool> systemRunning;
extern atomic<bool> engineActive;
extern int clockTicks;
extern int cpuBusyTicks;
extern vector<string> ganttLog;

// Función auxiliar para verificar si un string representa un entero válido
static bool parseIntStrict(const string& str, int& outValue) {
    if (str.empty()) return false;
    size_t startIdx = 0;
    if (str[0] == '-' || str[0] == '+') {
        if (str.size() == 1) return false;
        startIdx = 1;
    }
    for (size_t i = startIdx; i < str.size(); ++i) {
        if (!isdigit(static_cast<unsigned char>(str[i]))) {
            return false;
        }
    }
    try {
        outValue = stoi(str);
        return true;
    } catch (...) {
        return false;
    }
}

//tabla de comandos disponibles
static void printHelp() {
    cout << "\n--- COMANDOS DISPONIBLES ---\n"
         << "  create <nombre> <burst> [prioridad]   Crea un proceso (prioridad 1-5, defecto 3)\n"
         << "  load <archivo>                        Carga procesos por lotes desde un archivo\n"
         << "  ps                                    Muestra la tabla de procesos actual\n"
         << "  pcb <PID>                             Muestra el detalle del PCB indicado\n"
         << "  set_sched <algoritmo> [quantum]       Configura RR o SRTF (quantum defecto 2)\n"
         << "  set_speed <ms_por_tick>               Ajusta retardo por tick en ms (50 a 5000)\n"
         << "  start                                 Inicia o reanuda la simulación de CPU\n"
         << "  pause                                 Pausa el reloj simulado de la CPU\n"
         << "  gantt                                 Muestra el diagrama de Gantt acumulado\n"
         << "  stats                                 Muestra métricas globales del sistema\n"
         << "  help                                  Muestra esta ayuda\n"
         << "  exit                                  Detiene hilos, libera memoria y sale\n\n";
}

// pantalla de procesos
static void printProcessTable() {
    vector<PCB*> list = globalProcessQueue.getAllProcesses();

    cout << "\n"
         << left << setw(6)  << "PID"
         << left << setw(15) << "NOMBRE"
         << left << setw(12) << "ESTADO"
         << left << setw(16) << "BURST RESTANTE"
         << left << setw(10) << "PRIORIDAD" << "\n"
         << string(63, '-') << "\n";

    if (list.empty()) {
        cout << "(No hay procesos registrados en el sistema)\n\n";
        return;
    }

    for (PCB* p : list) {
        if (!p) continue;
        cout << left << setw(6)  << p->pid
             << left << setw(15) << p->name
             << left << setw(12) << stateToString(p->state)
             << left << setw(16) << (to_string(p->remaining_time) + "s")
             << left << setw(10) << p->priority << "\n";
    }
    cout << "\n";
}

// pantalla de detalle de un PCB
static void printPCBDetail(int pid) {
    PCB* p = globalProcessQueue.getProcessByPID(pid);
    if (!p) {
        cout << "[ERROR DE PARAMETRO]: No existe un proceso con PID " << pid << ".\n";
        return;
    }

    cout << "\n========================================\n"
         << "CONTROL BLOCK DE PROCESO (PCB)\n"
         << "========================================\n"
         << "PID                 : " << p->pid << "\n"
         << "Nombre del Proceso  : " << p->name << "\n"
         << "Estado Actual       : " << stateToString(p->state) << "\n"
         << "Prioridad           : " << p->priority << "\n"
         << "Tiempo de Llegada   : " << p->arrival_time << " ticks\n"
         << "Rafaga Inicial      : " << p->burst_time << " ticks\n"
         << "Rafaga Restante     : " << p->remaining_time << " ticks\n"
         << "Tiempo de Espera    : " << p->waiting_time << " ticks\n";

    if (p->state == ProcessState::TERMINATED) {
        cout << "Tiempo de Retorno   : " << p->turnaround_time << " ticks\n";
    } else {
        cout << "Tiempo de Retorno   : N/A (En ejecucion / pendiente)\n";
    }

    if (p->response_time >= 0) {
        cout << "Tiempo de Respuesta : " << p->response_time << " ticks\n";
    } else {
        cout << "Tiempo de Respuesta : N/A\n";
    }
    cout << "========================================\n\n";
}

// Función principal del hilo de la CLI: verifica comandos del usuario y ejecuta acciones correspondientes
void* runCLIThread(void* arg) {
    (void)arg;
    string line;

    while (systemRunning.load()) {
        cout << "> " << flush;
        if (!getline(cin, line)) {
            // Si se cierra stdin (EOF), salimos limpiamente
            systemRunning.store(false);
            engineActive.store(false);
            break;
        }

        stringstream ss(line);
        string cmd;
        if (!(ss >> cmd)) {
            continue; // Línea en blanco
        }

        vector<string> args;
        string token;
        while (ss >> token) {
            args.push_back(token);
        }

        if (cmd == "help") {
            if (!args.empty()) {
                cout << "[ERROR DE SINTAXIS]: El comando 'help' no recibe argumentos.\n";
                continue;
            }
            printHelp();

        } else if (cmd == "create") {
            if (args.size() < 2 || args.size() > 3) {
                cout << "[ERROR DE SINTAXIS]: Cantidad o tipo de parametros invalido. "
                     << "Uso: create <nombre> <burst> [prioridad]\n";
                continue;
            }

            string name = args[0];
            int burst = 0;
            int priority = 3;

            if (!parseIntStrict(args[1], burst) || burst <= 0) {
                cout << "[ERROR DE TIPO]: <burst> debe ser un entero mayor que 0.\n";
                continue;
            }

            if (args.size() == 3) {
                if (!parseIntStrict(args[2], priority) || priority < 1 || priority > 5) {
                    cout << "[ERROR DE PARAMETRO]: [prioridad] debe ser un entero entre 1 y 5.\n";
                    continue;
                }
            }

            // Si el simulador ya avanzó ticks, arrival_time puede ser clockTicks actual o 0 si aún no inicia
            int arrival = clockTicks;
            PCB* proc = new PCB(nextPID++, name, burst, priority, arrival);
            proc->state = ProcessState::READY;
            globalProcessQueue.addProcess(proc);

            cout << "[OK]: Proceso '" << proc->name << "' creado con PID " << proc->pid
                 << " (Burst: " << proc->burst_time << ", Prioridad: " << proc->priority << ").\n";

        } else if (cmd == "load") {
            if (args.size() != 1) {
                cout << "[ERROR DE SINTAXIS]: Uso correcto: load <archivo>\n";
                continue;
            }
            loadWorkload(args[0]);

        } else if (cmd == "ps") {
            if (!args.empty()) {
                cout << "[ERROR DE SINTAXIS]: El comando 'ps' no recibe argumentos.\n";
                continue;
            }
            printProcessTable();

        } else if (cmd == "pcb") {
            if (args.size() != 1) {
                cout << "[ERROR DE SINTAXIS]: Uso correcto: pcb <PID>\n";
                continue;
            }
            int pid = 0;
            if (!parseIntStrict(args[0], pid) || pid <= 0) {
                cout << "[ERROR DE TIPO]: El PID debe ser un numero entero positivo.\n";
                continue;
            }
            printPCBDetail(pid);

        } else if (cmd == "set_sched") {
            if (args.size() < 1 || args.size() > 2) {
                cout << "[ERROR DE SINTAXIS]: Uso correcto: set_sched <algoritmo> [quantum]\n";
                continue;
            }

            if (args[0] == "RR") {
                int quantum = 2;
                if (args.size() == 2) {
                    if (!parseIntStrict(args[1], quantum) || quantum <= 0) {
                        cout << "[ERROR DE PARAMETRO]: El quantum debe ser un entero mayor que 0.\n";
                        continue;
                    }
                }
                setAlgorithm(Algorithm::RR, quantum);
                cout << "[OK]: Algoritmo configurado a RR (quantum = " << quantum << ").\n";

            } else if (args[0] == "SRTF") {
                if (args.size() == 2) {
                    cout << "[ADVERTENCIA]: SRTF no utiliza quantum; se ignorara el parametro extra.\n";
                }
                setAlgorithm(Algorithm::SRTF, 2);
                cout << "[OK]: Algoritmo configurado a SRTF.\n";

            } else {
                cout << "[ERROR DE PARAMETRO]: Algoritmo no reconocido. Algoritmos validos: RR, SRTF.\n";
            }

        } else if (cmd == "set_speed") {
            if (args.size() != 1) {
                cout << "[ERROR DE SINTAXIS]: Uso correcto: set_speed <ms_por_tick>\n";
                continue;
            }
            int ms = 0;
            if (!parseIntStrict(args[0], ms) || ms < 50 || ms > 5000) {
                cout << "[ERROR DE PARAMETRO]: <ms_por_tick> debe ser un entero entre 50 y 5000.\n";
                continue;
            }
            setSpeed(ms);
            cout << "[OK]: Velocidad del reloj ajustada a " << ms << " ms por tick.\n";

        } else if (cmd == "start") {
            if (!args.empty()) {
                cout << "[ERROR DE SINTAXIS]: El comando 'start' no recibe argumentos.\n";
                continue;
            }
            startSimulation();
            cout << "[OK]: Motor de CPU iniciado/reanudado.\n";

        } else if (cmd == "pause") {
            if (!args.empty()) {
                cout << "[ERROR DE SINTAXIS]: El comando 'pause' no recibe argumentos.\n";
                continue;
            }
            pauseSimulation();
            cout << "[OK]: Motor de CPU pausado.\n";

        } else if (cmd == "gantt") {
            if (!args.empty()) {
                cout << "[ERROR DE SINTAXIS]: El comando 'gantt' no recibe argumentos.\n";
                continue;
            }
            globalProcessQueue.lockQueue();
            cout << "\nDIAGRAMA DE GANTT (0-" << clockTicks << " ticks):\n";
            if (ganttLog.empty()) {
                cout << "(Sin ejecuciones registradas aun)\n";
            } else {
                for (size_t i = 0; i < ganttLog.size(); ++i) {
                    cout << ganttLog[i];
                    if (i + 1 < ganttLog.size()) cout << " -> ";
                }
                cout << "\n";
            }
            cout << "\n";
            globalProcessQueue.unlockQueue();

        } else if (cmd == "stats") {
            if (!args.empty()) {
                cout << "[ERROR DE SINTAXIS]: El comando 'stats' no recibe argumentos.\n";
                continue;
            }
            globalProcessQueue.lockQueue();
            vector<PCB*> all = globalProcessQueue.getAllProcesses();
            int total = static_cast<int>(all.size());
            int finished = 0;
            double sumWT = 0.0, sumTAT = 0.0, sumRT = 0.0;
            int rtCount = 0;

            for (PCB* p : all) {
                if (!p) continue;
                if (p->state == ProcessState::TERMINATED) {
                    finished++;
                    sumWT += p->waiting_time;
                    sumTAT += p->turnaround_time;
                }
                if (p->response_time >= 0) {
                    sumRT += p->response_time;
                    rtCount++;
                }
            }

            double avgWT = (finished > 0) ? (sumWT / finished) : 0.0;
            double avgTAT = (finished > 0) ? (sumTAT / finished) : 0.0;
            double avgRT = (rtCount > 0) ? (sumRT / rtCount) : 0.0;
            double cpuUsage = (clockTicks > 0) ? (static_cast<double>(cpuBusyTicks) / clockTicks) * 100.0 : 0.0;
            int ticksSnapshot = clockTicks;
            globalProcessQueue.unlockQueue();

            cout << "\nESTADISTICAS DEL SISTEMA:\n"
                 << "Procesos Finalizados      : " << finished << "/" << total << "\n"
                 << "Tiempo Promedio de Espera : " << fixed << setprecision(2) << avgWT << " ticks\n"
                 << "Tiempo Promedio de Retorno: " << fixed << setprecision(2) << avgTAT << " ticks\n"
                 << "Tiempo de Respuesta Prom. : " << fixed << setprecision(2) << avgRT << " ticks\n"
                 << "Uso de CPU (0-" << ticksSnapshot << " ticks)   : " << fixed << setprecision(1) << cpuUsage << "%\n\n";

        } else if (cmd == "exit") {
            if (!args.empty()) {
                cout << "[ERROR DE SINTAXIS]: El comando 'exit' no recibe argumentos.\n";
                continue;
            }
            cout << "[INFO]: Deteniendo simulacion y liberando recursos...\n";
            engineActive.store(false);
            systemRunning.store(false);
            break;

        } else {
            cout << "[ERROR]: Comando no reconocido '" << cmd << "'. Escribe 'help' para ver comandos.\n";
        }
    }

    return nullptr;
}

} // namespace KernelSim