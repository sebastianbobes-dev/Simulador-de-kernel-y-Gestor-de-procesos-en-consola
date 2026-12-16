#include "hilo_CLI.h"
#include "pcb.h"
#include "cola.h"
#include "scheduler.h"
#include "loader.h"
#include "mmu.h"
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
extern ProcesoCola globalCola;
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
         << "  create <nombre> <burst> <tam_kb> [prio]   Crea un proceso (prio 1-5, defecto 3)\n"
         << "  load <archivo>                            Carga por lotes (NOMBRE,BURST,PRIO,ARRIVAL,TAM_KB)\n"
         << "  ps                                        Tabla de procesos\n"
         << "  pcb <PID>                                 Detalle del PCB\n"
         << "  set_sched <RR|SRTF> [quantum]             Configura planificador (quantum defecto 2)\n"
         << "  set_speed <ms_por_tick>                   Velocidad del reloj (50-5000 ms)\n"
         << "  set_repl <FIFO|LRU>                       Politica de reemplazo de paginas\n"
         << "  start / pause                             Inicia / pausa el motor de CPU\n"
         << "  gantt                                     Diagrama de Gantt acumulado\n"
         << "  stats                                     Metricas globales\n"
         << "  mem                                       Mapa fisico de la RAM (8 marcos)\n"
         << "  pagetable <PID>                           Tabla de paginas del proceso\n"
         << "  pagefaults                                Historial de page faults / reemplazos\n"
         << "  help                                      Esta ayuda\n"
         << "  exit                                      Detiene el sistema y sale\n\n";
} 

// pantalla de procesos
static void printProcessTable() {
    globalCola.lockCola();
    vector<PCB*> list = globalCola.getAllProcesosLocked();

    cout << "\n"
         << left << setw(6)  << "PID"
         << left << setw(15) << "NOMBRE"
         << left << setw(12) << "ESTADO"
         << left << setw(16) << "BURST RESTANTE"
         << left << setw(10) << "PRIORIDAD" << "\n"
         << string(63, '-') << "\n";

    if (list.empty()) {
        cout << "(No hay procesos registrados en el sistema)\n\n";
    } else {
        for (PCB* p : list) {
            if (!p) continue;
            cout << left << setw(6)  << p->pid
                 << left << setw(15) << p->name
                 << left << setw(12) << stateToString(p->state)
                 << left << setw(16) << (to_string(p->remaining_burst) + "s")
                 << left << setw(10) << p->priority << "\n";
        }
        cout << "\n";
    }

    globalCola.unlockCola();
}

// pantalla de detalle de un PCB
static void printPCBDetail(int pid) {
    globalCola.lockCola();
    PCB* p = globalCola.getProcesoByPIDLocked(pid);
    if (!p) {
        globalCola.unlockCola();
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
         << "Rafaga Restante     : " << p->remaining_burst << " ticks\n"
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
    globalCola.unlockCola();
}

static void printMemoryMap() {
    vector<Frame> snap = globalMMU.getRamSnapshot();
    cout << "\nMAPA DE MEMORIA PRINCIPAL (64 KB / 8 Marcos de 8 KB)\n"
         << "Politica de Reemplazo: " << globalMMU.getPolicyName()
         << " | Conjunto Residente: 3 marcos\n"
         << "==================================================\n";

    for (int i = 0; i < 4; ++i) {
        const Frame& L = snap[i];
        const Frame& R = snap[i + 4];
        ostringstream lc, rc;
        if (L.is_free) lc << "[FREE]";
        else lc << "[PID " << L.owner_pid << " - Pag " << L.loaded_page << "]";
        if (R.is_free) rc << "[FREE]";
        else rc << "[PID " << R.owner_pid << " - Pag " << R.loaded_page << "]";
        cout << "Marco 0" << L.frame_id << " : " << left << setw(24) << lc.str()
             << "Marco 0" << R.frame_id << " : " << rc.str() << "\n";
    }

    int occupied = 0;
    for (const Frame& f : snap) if (!f.is_free) occupied++;
    double pct = (occupied * 100.0) / TOTAL_FRAMES;
    cout << "==================================================\n"
         << "Marcos Ocupados: " << occupied << " / " << TOTAL_FRAMES
         << " (" << fixed << setprecision(2) << pct << "%)\n\n";
}

static void printPageTable(int pid) {
    ProcessMemoryInfo info;
    if (!globalMMU.getProcessMemorySnapshot(pid, info)) {
        cout << "[ERROR DE PARAMETRO]: No existe informacion de memoria para PID "
             << pid << ".\n";
        return;
    }
    cout << "\nTABLA DE PAGINAS - PID " << info.pid << " (" << info.process_name << ")\n"
         << "Tamano: " << info.size_kb << " KB | Paginas totales: " << info.total_pages << "\n"
         << "==================================================\n"
         << left << setw(10) << "Pag.Log"
         << left << setw(10) << "Marco"
         << left << setw(8)  << "Pres."
         << left << setw(12) << "TickCarga"
         << left << setw(12) << "UltimoAcceso" << "\n"
         << string(52, '-') << "\n";

    for (const PageTableEntry& e : info.page_table) {
        string marco = (e.frame_number >= 0) ? to_string(e.frame_number) : "-";
        string pres  = e.present ? "1" : "0";
        string carga = (e.load_tick >= 0)        ? to_string(e.load_tick)        : "-";
        string uso   = (e.last_access_tick >= 0) ? to_string(e.last_access_tick) : "-";
        cout << left << setw(10) << e.page_number
             << left << setw(10) << marco
             << left << setw(8)  << pres
             << left << setw(12) << carga
             << left << setw(12) << uso << "\n";
    }

    cout << "\nSecuencia de referencias generada:\n[";
    for (size_t i = 0; i < info.ref_string.size(); ++i) {
        if (i) cout << ", ";
        cout << info.ref_string[i];
    }
    cout << "]\n\n";
}

static void printPageFaults() {
    vector<MemoryEvent> hist = globalMMU.getEventHistory();
    cout << "\nHISTORIAL DE EVENTOS DE MEMORIA\n"
         << "==================================================\n";
    if (hist.empty()) {
        cout << "(Sin eventos registrados aun)\n";
    } else {
        cout << left << setw(6)  << "Tick"
             << left << setw(6)  << "PID"
             << left << setw(10) << "PagSol"
             << left << setw(14) << "Tipo"
             << left << setw(10) << "Marco"
             << left << setw(10) << "VicPag"
             << left << setw(10) << "VicMarco" << "\n"
             << string(66, '-') << "\n";
        for (const MemoryEvent& e : hist) {
            const char* tipo = "?";
            switch (e.type) {
                case EVENT_PAGE_HIT:            tipo = "HIT";          break;
                case EVENT_PAGE_FAULT_ALLOC:    tipo = "FAULT_ALLOC";  break;
                case EVENT_PAGE_FAULT_REPLACE:  tipo = "FAULT_REPL";   break;
            }
            string vp = (e.victim_page  >= 0) ? to_string(e.victim_page)  : "-";
            string vf = (e.victim_frame >= 0) ? to_string(e.victim_frame) : "-";
            cout << left << setw(6)  << e.tick
                 << left << setw(6)  << e.pid
                 << left << setw(10) << e.requested_page
                 << left << setw(14) << tipo
                 << left << setw(10) << e.frame_assigned
                 << left << setw(10) << vp
                 << left << setw(10) << vf << "\n";
        }
    }
    cout << "==================================================\n"
         << "Total HITS       : " << globalMMU.getTotalHits()         << "\n"
         << "Total FAULTS     : " << globalMMU.getTotalFaults()       << "\n"
         << "Total REPLACEMENT: " << globalMMU.getTotalReplacements() << "\n\n";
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
            if (args.size() < 3 || args.size() > 4) {
                cout << "[ERROR DE SINTAXIS]: Cantidad o tipo de parametros invalido. "
                     << "Uso: create <nombre> <burst> <tamaño> [prioridad] \n";
                continue;
            }

            string name = args[0];
            int burst = 0;
            int priority = 3;
            int size_kb = 8;

            if (!parseIntStrict(args[1], burst) || burst <= 0) {
                cout << "[ERROR DE TIPO]: <burst> debe ser un entero mayor que 0.\n";
                continue;
            }

            if (!parseIntStrict(args[2], size_kb) || size_kb <= 0) {
                cout << "[ERROR DE PARAMETRO]: <tam_kb> debe ser un entero mayor que 0.\n";
                continue;
            }

            if (args.size() == 4) {
                if (!parseIntStrict(args[3], priority) || priority < 1 || priority > 5) {
                    cout << "[ERROR DE PARAMETRO]: [prioridad] debe ser un entero entre 1 y 5.\n";
                    continue;
                }
            }

            // Si el simulador ya avanzó ticks, arrival_time corresponde al tick actual
            globalCola.lockCola();
            int arrival = clockTicks;
            globalCola.unlockCola();

            PCB* proc = new PCB(nextPID++, name, burst, size_kb, priority, arrival);
            if (!KernelSim::globalMMU.registerProcess(proc->pid, proc->name, size_kb, burst)) {
                cout << "[ERROR]: No se pudo registrar memoria para el proceso '" << proc->name << "'.\n";
                delete proc;
                continue;
            }
            proc->state = ProcessState::READY;
            globalCola.addProceso(proc);

            cout << "[OK]: Proceso '" << proc->name << "' creado con PID " << proc->pid
                 << " (Burst: " << proc->burst_time << ", Tam: " << size_kb
                 << " KB, Prioridad: " << proc->priority << ").\n";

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
                setAlgoritmo(Algorithm::RR, quantum);
                cout << "[OK]: Algoritmo configurado a RR (quantum = " << quantum << ").\n";

            } else if (args[0] == "SRTF") {
                if (args.size() == 2) {
                    cout << "[ADVERTENCIA]: SRTF no utiliza quantum; se ignorara el parametro extra.\n";
                }
                setAlgoritmo(Algorithm::SRTF, 2);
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
            startSimulacion();
            cout << "[OK]: Motor de CPU iniciado/reanudado.\n";

        } else if (cmd == "pause") {
            if (!args.empty()) {
                cout << "[ERROR DE SINTAXIS]: El comando 'pause' no recibe argumentos.\n";
                continue;
            }
            pauseSimulacion();
            cout << "[OK]: Motor de CPU pausado.\n";

        } else if (cmd == "gantt") {
            if (!args.empty()) {
                cout << "[ERROR DE SINTAXIS]: El comando 'gantt' no recibe argumentos.\n";
                continue;
            }
            globalCola.lockCola();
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
            globalCola.unlockCola();

        } else if (cmd == "stats") {
            if (!args.empty()) {
                cout << "[ERROR DE SINTAXIS]: El comando 'stats' no recibe argumentos.\n";
                continue;
            }
            globalCola.lockCola();
            vector<PCB*> all = globalCola.getAllProcesosLocked();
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
            globalCola.unlockCola();

            cout << "\nESTADISTICAS DEL SISTEMA:\n"
                 << "Procesos Finalizados      : " << finished << "/" << total << "\n"
                 << "Tiempo Promedio de Espera : " << fixed << setprecision(2) << avgWT << " ticks\n"
                 << "Tiempo Promedio de Retorno: " << fixed << setprecision(2) << avgTAT << " ticks\n"
                 << "Tiempo de Respuesta Prom. : " << fixed << setprecision(2) << avgRT << " ticks\n"
                 << "Uso de CPU (0-" << ticksSnapshot << " ticks)   : " << fixed << setprecision(1) << cpuUsage << "%\n\n";

        } else if (cmd == "set_repl") {
            if (args.size() != 1) {
                cout << "[ERROR DE SINTAXIS]: Uso correcto: set_repl <FIFO|LRU>\n";
                continue;
            }
            if (args[0] == "FIFO") {
                globalMMU.setReplacementPolicy(POLICY_FIFO);
                cout << "[OK]: Politica de reemplazo configurada a FIFO.\n";
            } else if (args[0] == "LRU") {
                globalMMU.setReplacementPolicy(POLICY_LRU);
                cout << "[OK]: Politica de reemplazo configurada a LRU.\n";
            } else {
                cout << "[ERROR DE PARAMETRO]: Politica no reconocida. Validas: FIFO, LRU.\n";
            }

        } else if (cmd == "mem") {
            if (!args.empty()) {
                cout << "[ERROR DE SINTAXIS]: El comando 'mem' no recibe argumentos.\n";
                continue;
            }
            printMemoryMap();

        } else if (cmd == "pagetable") {
            if (args.size() != 1) {
                cout << "[ERROR DE SINTAXIS]: Uso correcto: pagetable <PID>\n";
                continue;
            }
            int pid = 0;
            if (!parseIntStrict(args[0], pid) || pid <= 0) {
                cout << "[ERROR DE TIPO]: El PID debe ser un numero entero positivo.\n";
                continue;
            }
            printPageTable(pid);

        } else if (cmd == "pagefaults") {
            if (!args.empty()) {
                cout << "[ERROR DE SINTAXIS]: El comando 'pagefaults' no recibe argumentos.\n";
                continue;
            }
            printPageFaults();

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