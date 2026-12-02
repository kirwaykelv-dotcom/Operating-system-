/*
 * BRR - Boosted Round Robin  (a simple twist on Round Robin)
 *
 * Rules:
 * 1. NEW processes (never run yet) go first, with a slice of 6 units.
 *    -> short jobs finish immediately (fixes convoy effect + poor response)
 * 2. After that, processes share the CPU in Round Robin, but each turn's
 *    slice DOUBLES: 4, 8, 16 (max 16).
 *    -> long jobs switch less often (fewer context switches than fixed-quantum RR)
 * 3. AGING: any process that has waited more than AGE_LIMIT units jumps to the front.
 *    -> nobody starves (fixes starvation of SJF/Priority)
 * 4. At most 45 processes are kept in memory.
 *
 * Compile: gcc -O2 -Wall -o brr_scheduler brr_scheduler.c
 * Run:     ./brr_scheduler
 */
#include <stdio.h>
#include <stdlib.h>

#define N          45     /* number of processes simulated        */
#define MAX_PROCS  45     /* memory limit (processes in memory)   */
#define CS_COST    1      /* context switch cost (time units)     */
#define FIRST_SLICE 6
#define BASE_Q     4
#define MAX_Q      16
#define AGE_LIMIT  100
#define RR_Q       4

typedef struct {
    int pid, arrival, burst;
    int remaining, turns, ready_since, first_run, finish;
} Proc;

typedef enum { FCFS, SJF, RR, BRR } Policy;

typedef struct {
    double avg_wait, avg_resp, cpu_util, fairness;
    int max_wait, switches;
} Result;

/* ---------- workload ---------- */
static void generate(Proc p[]) {
    srand(7);
    for (int i = 0; i < N; i++) {
        p[i].pid = i + 1;
        /* mix of short (2-8) and long (20-60) jobs */
        p[i].burst = (rand() % 100 < 60) ? 2 + rand() % 7 : 20 + rand() % 41;
        p[i].arrival = rand() % 61;
    }
}

static void reset(Proc p[]) {
    for (int i = 0; i < N; i++) {
        p[i].remaining = p[i].burst;
        p[i].turns = 0;
        p[i].ready_since = p[i].arrival;
        p[i].first_run = -1;
        p[i].finish = -1;
    }
}

static int by_arrival(const void *a, const void *b) {
    const Proc *x = *(Proc *const *)a, *y = *(Proc *const *)b;
    if (x->arrival != y->arrival) return x->arrival - y->arrival;
    return x->pid - y->pid;
}

/* ---------- policies ---------- */
/* returns index (in ready[]) of the process to run next */
static int pick(Policy pol, Proc *ready[], int n, int t) {
    int best = -1;

    if (pol == BRR) {
        /* rule 3: aged processes first (oldest waiting first) */
        for (int i = 0; i < n; i++)
            if (t - ready[i]->ready_since > AGE_LIMIT &&
                (best < 0 || ready[i]->ready_since < ready[best]->ready_since ||
                 (ready[i]->ready_since == ready[best]->ready_since &&
                  ready[i]->pid < ready[best]->pid)))
                best = i;
        if (best >= 0) return best;
        /* rule 1: new processes (never run), earliest arrival first */
        for (int i = 0; i < n; i++)
            if (ready[i]->turns == 0 &&
                (best < 0 || ready[i]->arrival < ready[best]->arrival ||
                 (ready[i]->arrival == ready[best]->arrival &&
                  ready[i]->pid < ready[best]->pid)))
                best = i;
        if (best >= 0) return best;
    }

    for (int i = 0; i < n; i++) {
        if (best < 0) { best = i; continue; }
        Proc *a = ready[i], *b = ready[best];
        int better = 0;
        switch (pol) {
        case FCFS: better = a->arrival != b->arrival ? a->arrival < b->arrival : a->pid < b->pid; break;
        case SJF:  better = a->burst   != b->burst   ? a->burst   < b->burst   : a->pid < b->pid; break;
        default:   /* RR and BRR main queue: who has waited longest */
                   better = a->ready_since != b->ready_since ? a->ready_since < b->ready_since : a->pid < b->pid;
        }
        if (better) best = i;
    }
    return best;
}

static int quantum(Policy pol, const Proc *p) {
    switch (pol) {
    case FCFS:
    case SJF: return p->remaining;              /* non-preemptive */
    case RR:  return RR_Q;
    default:  /* BRR */
        if (p->turns == 0) return FIRST_SLICE;  /* rule 1 */
        int q = BASE_Q << (p->turns - 1);       /* rule 2: 4, 8, 16, ... */
        return q > MAX_Q ? MAX_Q : q;
    }
}

/* ---------- simulator ---------- */
static Result simulate(Proc p[], Policy pol) {
    Proc *pending[N], *ready[MAX_PROCS], *last = NULL;
    int nready = 0, pi = 0, done = 0, t = 0, switches = 0;

    reset(p);
    for (int i = 0; i < N; i++) pending[i] = &p[i];
    qsort(pending, N, sizeof(Proc *), by_arrival);

    while (done < N) {
        /* admit arrivals while memory allows */
        while (pi < N && pending[pi]->arrival <= t && nready < MAX_PROCS)
            ready[nready++] = pending[pi++];

        if (nready == 0) {                       /* CPU idle */
            t = pending[pi]->arrival;
            last = NULL;
            continue;
        }

        int idx = pick(pol, ready, nready, t);
        Proc *run = ready[idx];

        if (last != NULL && last != run) { t += CS_COST; switches++; }
        if (run->first_run < 0) run->first_run = t;

        int q = quantum(pol, run);
        if (q > run->remaining) q = run->remaining;
        t += q;
        run->remaining -= q;
        run->turns++;
        run->ready_since = t;
        last = run;

        if (run->remaining == 0) {
            run->finish = t;
            ready[idx] = ready[--nready];        /* remove from ready list */
            done++;
        }
    }

    Result r = {0};
    double sum_n = 0, sum_n2 = 0;
    long burst_sum = 0;
    for (int i = 0; i < N; i++) {
        int wait = p[i].finish - p[i].arrival - p[i].burst;
        double nt = (double)(p[i].finish - p[i].arrival) / p[i].burst;
        r.avg_wait += wait;
        r.avg_resp += p[i].first_run - p[i].arrival;
        if (wait > r.max_wait) r.max_wait = wait;
        sum_n += nt;
        sum_n2 += nt * nt;
        burst_sum += p[i].burst;
    }
    r.avg_wait /= N;
    r.avg_resp /= N;
    r.switches = switches;
    r.cpu_util = 100.0 * burst_sum / t;
    r.fairness = (sum_n * sum_n) / (N * sum_n2);   /* Jain's index */
    return r;
}

int main(void) {
    Proc procs[N];
    const char *names[] = { "FCFS", "SJF (oracle)", "Round Robin q=4", "BRR (new)" };
    Policy pols[] = { FCFS, SJF, RR, BRR };

    generate(procs);
    printf("Simulating %d processes (memory limit = %d)\n\n", N, MAX_PROCS);
    printf("%-16s%8s%8s%8s%7s%7s%7s\n", "Algorithm", "AvgWait", "AvgResp",
           "MaxWait", "CtxSw", "CPU%", "Fair");
    printf("----------------------------------------------------------------\n");
    for (int i = 0; i < 4; i++) {
        Result r = simulate(procs, pols[i]);
        printf("%-16s%8.1f%8.1f%8d%7d%7.1f%7.2f\n", names[i], r.avg_wait,
               r.avg_resp, r.max_wait, r.switches, r.cpu_util, r.fairness);
    }

    simulate(procs, BRR);
    printf("\nPer-process results under BRR:\n");
    printf("%4s%5s%6s%6s%7s%6s\n", "PID", "Arr", "Burst", "Start", "Finish", "Wait");
    for (int i = 0; i < N; i++)
        printf("%4d%5d%6d%6d%7d%6d\n", procs[i].pid, procs[i].arrival, procs[i].burst,
               procs[i].first_run, procs[i].finish,
               procs[i].finish - procs[i].arrival - procs[i].burst);
    return 0;
}
