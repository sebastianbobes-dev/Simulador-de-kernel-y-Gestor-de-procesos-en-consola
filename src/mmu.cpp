#include "../include/mmu.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <ctime>

namespace KernelSim {
    
    MMU globalMMU;


    MMU::MMU()
        : policy(POLICY_FIFO),
        total_hits(0),
        total_faults(0),
        total_replacements(0) {
        pthread_mutex_init(&mmu_mutex, nullptr);

        ram.reserve(TOTAL_FRAMES);
        for (int i = 0; i < TOTAL_FRAMES; ++i) {
            ram.push_back(Frame{i, true, -1, -1, -1, -1});
        }

        // Semilla inicial para la secuencia aleatoria de referencias
        static bool seeded = false;
        if (!seeded) {
            std::srand(static_cast<unsigned int>(std::time(nullptr)));
            seeded = true;
        }
    }

    MMU::~MMU() {
        pthread_mutex_destroy(&mmu_mutex);
    }

    void MMU::lock() {
        pthread_mutex_lock(&mmu_mutex);
    }

    void MMU::unlock() {
        pthread_mutex_unlock(&mmu_mutex);
    }

    void MMU::setReplacementPolicy(ReplacementPolicy new_policy) {
        lock();
        policy = new_policy;
        unlock();
    }

    ReplacementPolicy MMU::getReplacementPolicy() const {
        return policy;
    }

    std::string MMU::getPolicyName() const {
        return (policy == POLICY_FIFO) ? "FIFO" : "LRU";
    }

    int MMU::findFreeFrameLocked() const {
        for (const auto& frame : ram) {
            if (frame.is_free) {
                return frame.frame_id;
            }
        }
        return -1; // No hay marcos libres en la RAM global
    }

    int MMU::selectVictimFrameLocked(ProcessMemoryInfo& proc_mem) const {
        if (proc_mem.resident_frames.empty()) {
            return -1;
        }

        int victim_frame_id = proc_mem.resident_frames.front();
        const Frame& initial_frame = ram[victim_frame_id];
        int best_metric = (policy == POLICY_FIFO) ? initial_frame.load_tick
                                                : initial_frame.last_access_tick;

        // Evalúa únicamente los marcos residentes del propio proceso (reemplazo local)
        for (int frame_id : proc_mem.resident_frames) {
            const Frame& f = ram[frame_id];
            int metric = (policy == POLICY_FIFO) ? f.load_tick : f.last_access_tick;
            if (metric < best_metric) {
                best_metric = metric;
                victim_frame_id = frame_id;
            }
        }

        return victim_frame_id;
    }

    bool MMU::registerProcess(int pid, const std::string& name, int size_kb, int burst_time) {
        if (size_kb <= 0 || burst_time <= 0) {
            return false;
        }

        lock();

        ProcessMemoryInfo info;
        info.pid = pid;
        info.process_name = name;
        info.size_kb = size_kb;
        info.total_pages = static_cast<int>(std::ceil(static_cast<double>(size_kb) / FRAME_SIZE_KB));
        if (info.total_pages < 1) {
            info.total_pages = 1;
        }

        // Inicializar tabla de páginas con bit de presencia P = 0
        info.page_table.reserve(info.total_pages);
        for (int p = 0; p < info.total_pages; ++p) {
            info.page_table.push_back(PageTableEntry{p, -1, false, -1, -1});
        }

        // Generar secuencia aleatoria de referencias de longitud igual a burst_time en [0, total_pages - 1]
        info.ref_string.reserve(burst_time);
        for (int i = 0; i < burst_time; ++i) {
            int ref_page = std::rand() % info.total_pages;
            info.ref_string.push_back(ref_page);
        }

        process_tables[pid] = info;

        unlock();
        return true;
    }

    void MMU::releaseProcessMemory(int pid) {
        lock();

        auto it = process_tables.find(pid);
        if (it != process_tables.end()) {
            ProcessMemoryInfo& info = it->second;

            // Liberar todos los marcos físicos ocupados por este proceso
            for (int frame_id : info.resident_frames) {
                if (frame_id >= 0 && frame_id < TOTAL_FRAMES) {
                    ram[frame_id].is_free = true;
                    ram[frame_id].owner_pid = -1;
                    ram[frame_id].loaded_page = -1;
                    ram[frame_id].load_tick = -1;
                    ram[frame_id].last_access_tick = -1;
                }
            }
            info.resident_frames.clear();

            // Marcar entradas de su tabla de páginas como no presentes
            for (auto& entry : info.page_table) {
                entry.frame_number = -1;
                entry.present = false;
            }
        }

        unlock();
    }

    bool MMU::accessPage(int pid, int page_number, int current_tick, MemoryEvent& out_event) {
        lock();

        auto it = process_tables.find(pid);
        if (it == process_tables.end()) {
            unlock();
            return false;
        }

        ProcessMemoryInfo& info = it->second;
        if (page_number < 0 || page_number >= info.total_pages) {
            unlock();
            return false;
        }

        PageTableEntry& entry = info.page_table[page_number];
        out_event.tick = current_tick;
        out_event.pid = pid;
        out_event.process_name = info.process_name;
        out_event.requested_page = page_number;
        out_event.victim_page = -1;
        out_event.victim_frame = -1;

        // Caso 1: Page Hit (P == 1)
        if (entry.present && entry.frame_number != -1) {
            total_hits++;
            entry.last_access_tick = current_tick;
            ram[entry.frame_number].last_access_tick = current_tick;

            out_event.type = EVENT_PAGE_HIT;
            out_event.frame_assigned = entry.frame_number;
            event_history.push_back(out_event);

            unlock();
            return true;
        }

        // Caso 2: Page Fault (P == 0)
        total_faults++;

        // Subcaso 2a: El proceso aún tiene espacio en su conjunto residente (< 3 marcos)
        if (static_cast<int>(info.resident_frames.size()) < RESIDENT_SET_LIMIT) {
            int free_frame = findFreeFrameLocked();
            if (free_frame != -1) {
                ram[free_frame].is_free = false;
                ram[free_frame].owner_pid = pid;
                ram[free_frame].loaded_page = page_number;
                ram[free_frame].load_tick = current_tick;
                ram[free_frame].last_access_tick = current_tick;

                entry.frame_number = free_frame;
                entry.present = true;
                entry.load_tick = current_tick;
                entry.last_access_tick = current_tick;

                info.resident_frames.push_back(free_frame);

                out_event.type = EVENT_PAGE_FAULT_ALLOC;
                out_event.frame_assigned = free_frame;
                event_history.push_back(out_event);

                unlock();
                return true;
            }
        }

        // Subcaso 2b: Reemplazo local (FIFO o LRU) cuando el proceso ya tiene 3 marcos
        // Nota: Si la RAM global no tuviera marcos libres y el proceso tuviera < 3,
        // aquí también se puede afinar la política para el siguiente commit de Parte 2.
        int victim_frame_id = selectVictimFrameLocked(info);
        if (victim_frame_id != -1) {
            Frame& victim_frame = ram[victim_frame_id];
            int old_page = victim_frame.loaded_page;

            if (old_page >= 0 && old_page < info.total_pages) {
                info.page_table[old_page].present = false;
                info.page_table[old_page].frame_number = -1;
            }

            victim_frame.is_free = false;
            victim_frame.owner_pid = pid;
            victim_frame.loaded_page = page_number;
            victim_frame.load_tick = current_tick;
            victim_frame.last_access_tick = current_tick;

            entry.frame_number = victim_frame_id;
            entry.present = true;
            entry.load_tick = current_tick;
            entry.last_access_tick = current_tick;

            total_replacements++;
            out_event.type = EVENT_PAGE_FAULT_REPLACE;
            out_event.frame_assigned = victim_frame_id;
            out_event.victim_page = old_page;
            out_event.victim_frame = victim_frame_id;
            event_history.push_back(out_event);

            unlock();
            return true;
        }

        unlock();
        return false;
    }

    std::vector<Frame> MMU::getRamSnapshot() {
        lock();
        std::vector<Frame> snapshot = ram;
        unlock();
        return snapshot;
    }

    bool MMU::getProcessMemorySnapshot(int pid, ProcessMemoryInfo& out_info) {
        lock();
        auto it = process_tables.find(pid);
        if (it == process_tables.end()) {
            unlock();
            return false;
        }
        out_info = it->second;
        unlock();
        return true;
    }

    std::vector<MemoryEvent> MMU::getEventHistory() {
        lock();
        std::vector<MemoryEvent> history_copy = event_history;
        unlock();
        return history_copy;
    }

    int MMU::getTotalHits() const {
        return total_hits;
    }

    int MMU::getTotalFaults() const {
        return total_faults;
    }

    int MMU::getTotalReplacements() const {
        return total_replacements;
    }

} // namespace KernelSim  