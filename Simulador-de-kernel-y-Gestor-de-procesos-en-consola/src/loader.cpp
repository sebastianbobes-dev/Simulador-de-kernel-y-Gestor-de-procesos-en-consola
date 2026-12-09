#include "loader.h"
#include "pcb.h"
#include "cola.h"
#include <iostream>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cctype>

using namespace std;

namespace KernelSim {

// Variables globales de tu proyecto
extern ProcesoCola globalCola;
extern int nextPID;
extern int clockTicks;

static string trim(const string& str) {
    size_t first = str.find_first_not_of(" \t\r\n");
    if (first == string::npos) return "";
    size_t last = str.find_last_not_of(" \t\r\n");
    return str.substr(first, last - first + 1);
}

static bool parseStrictInt(const string& raw, int& value) {
    string s = trim(raw);
    if (s.empty()) return false;
    size_t idx = 0;
    if (s[0] == '-' || s[0] == '+') {
        if (s.size() == 1) return false;
        idx = 1;
    }
    for (size_t i = idx; i < s.size(); ++i) {
        if (!isdigit(static_cast<unsigned char>(s[i]))) return false;
    }
    try {
        value = stoi(s);
        return true;
    } catch (...) {
        return false;
    }
}

bool loadworkload(const string& filename) {
    ifstream file(filename);
    if (!file.is_open()) {
        cerr << "[Error]: No se pudo abrir el archivo " << filename << endl;
        return false;
    }

    string line;
    int loadedCount = 0;
    int lineNumber = 0;

    while (getline(file, line)) {
        lineNumber++;
        string cleanLine = trim(line);
        if (cleanLine.empty() || cleanLine[0] == '#') {
            continue; // Ignorar líneas vacías o comentarios
        }

        stringstream ss(cleanLine);
        string name, burstStr, prioStr, arrivalStr;

        // Extracción de los 4 parámetros separados por comas
        if (getline(ss, name, ',') &&
            getline(ss, burstStr, ',') &&
            getline(ss, prioStr, ',') &&
            getline(ss, arrivalStr)) {

            name.erase(remove_if(name.begin(), name.end(), ::isspace), name.end());
            if (name.empty()) {
                cerr << "[Error]: Nombre vacío en la línea " << lineNumber << ": " << cleanLine << endl;
                continue;
            }

            int burst = 0;
            int prio = 0;
            int arrival = 0;

            if (!parseStrictInt(burstStr, burst) ||
                !parseStrictInt(prioStr, prio) ||
                !parseStrictInt(arrivalStr, arrival)) {
                cerr << "[Error]: Formato inválido en la línea " << lineNumber << ": " << cleanLine << endl;
                continue;
            }

            // Validación de rangos permitidos
            if (burst <= 0 || prio < 1 || prio > 5 || arrival < 0) {
                cerr << "[Error]: Valores inválidos en la línea " << lineNumber << ": " << cleanLine << endl;
                continue;
            }

            // Crear la nueva instancia de PCB y agregarla a la cola global
            PCB* newProcess = new PCB(nextPID++, name, burst, prio, arrival);
            globalCola.addProceso(newProcess);
            loadedCount++;
        } else {
            cerr << "[Error]: Cantidad de columnas inválida en la línea " << lineNumber << ": " << cleanLine << endl;
        }
    }

    file.close();
    cout << "[Info]: Se cargaron " << loadedCount << " procesos desde el archivo " << filename << endl;
    return true;
}

} // namespace KernelSim