// Adapted from MacNativeGames games/totk/runtime/ipc.c @ b75be8c (MIT, Copyright (c) 2026 MacNativeGames
// contributors). Message framing per libnx sf/hipc.h, cmif.h, tipc.h (ISC), read for the layout only.
// In-process Horizon IPC: SVCs 0x15, 0x1F, 0x21, 0x22, the sm: service manager
// and the service table. The SDK client code runs unchanged: requests are read from the calling thread's message
// buffer (TLR, or the user buffer of 0x22) and answered in place. Unknown ports, services and commands stop with their
// name and id instead of returning a fake success. Also --probe-ipc.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host.h"
#include "ipc.h"
#include "platform/platform.h"

#define CMIF_IN_MAGIC 0x49434653u    // "SFCI"
#define CMIF_OUT_MAGIC 0x4f434653u   // "SFCO"
#define POINTER_BUFFER_SIZE 0x8000
#define R_INVALID_SIZE 0xCA01u
#define R_INVALID_ADDRESS 0xCC01u

enum { T_CLOSE = 2, T_REQUEST = 4, T_CONTROL = 5, T_REQUEST_CTX = 6, T_CONTROL_CTX = 7, T_TIPC_CLOSE = 15,
       T_TIPC_BASE = 16 };


static volatile int32_t g_live;
static volatile int64_t g_released, g_requests;
static _Thread_local const Cpu *t_req;   // guest context of the request being served

long ipc_sessions_live(void) { return plat_cas32(&g_live, 0, 0); }
uint64_t ipc_sessions_released(void) { return (uint64_t)plat_cas64(&g_released, 0, 0); }

// ---- sessions
uint32_t ipc_session_new(const char *name, IpcHandler handler, void *state, void (*close)(void *state)) {
    IpcSession *s = calloc(1, sizeof *s);
    if (!s) rt_fatal("ipc: session allocation");
    *s = (IpcSession){name, handler, state, close, 1};
    plat_inc32(&g_live);
    return kern_handle_new(KERN_SESSION, s);
}

static uint32_t session_clone(IpcSession *s) {
    ipc_session_retain(s);
    return kern_handle_new(KERN_SESSION, s);
}

void ipc_session_retain(IpcSession *s) {
    plat_inc32(&s->refs);
}

void ipc_session_release(IpcSession *s) {
    if (plat_dec32(&s->refs)) return;
    if (rt_trace & RT_TRACE_IPC) rt_log("ipc: %s closed", s->name);
    if (s->close) s->close(s->state);
    free(s);
    plat_dec32(&g_live);
    plat_inc64(&g_released);
}

void ipc_handle_closed(int kind, void *obj) {
    if (kind == KERN_TMEM) {
        free(obj);
        return;
    }
    if (kind != KERN_SESSION) rt_fatal("ipc_handle_closed: handle kind %d", kind);
    ipc_session_release(obj);
}

// ---- helpers for services
static int readable(uint64_t a, uint64_t n) { return plat_mem_readable(a, n); }

void ipc_backtrace(void) {
    const Cpu *c = t_req;
    if (!c) return;
    char d[160];
    rt_logf("  ipc request from %s\n", ldr_describe(c->x[30], d, sizeof d));
    uint64_t fp = c->x[29];
    for (int n = 0; n < 24 && fp && !(fp & 7) && readable(fp, 16); n++) {
        uint64_t next = LD64(fp), lr = LD64(fp + 8);
        rt_logf("  guest frame %2d: %s\n", n, ldr_describe(lr, d, sizeof d));
        if (next <= fp || next - fp > (64u << 20)) break;
        fp = next;
    }
}

void *ipc_guest(uint64_t addr, uint64_t size) {
    if ((!addr && size) || addr + size < addr || addr + size > RT_ADDRESS_LIMIT) {
        ipc_backtrace();
        rt_fatal("ipc: client buffer %#llx+%#llx", (unsigned long long)addr, (unsigned long long)size);
    }
    return (void *)(uintptr_t)addr;
}

const void *ipc_arg(const IpcRequest *rq, uint32_t off, uint32_t n) {
    if (off + n > rq->data_size) {
        ipc_backtrace();
        rt_fatal("ipc: command %u argument %u+%u beyond %u bytes", rq->cmd, off, n, rq->data_size);
    }
    return rq->data + off;
}

void ipc_out(IpcResponse *rs, const void *p, uint32_t n) {
    if (rs->data_size + n > sizeof rs->data) rt_fatal("ipc: response larger than %u bytes", (unsigned)sizeof rs->data);
    memcpy(rs->data + rs->data_size, p, n);
    rs->data_size += n;
}

void ipc_unimplemented(const IpcSession *s, const IpcRequest *rq) {
    fflush(stdout);
    rt_logf("ipc: %s command %u (type %u, data %u bytes, x%u a%u b%u w%u c%u, copy %u move %u)\n", s->name,
            rq->cmd, rq->type, rq->data_size, rq->nx, rq->na, rq->nb, rq->nw, rq->nc, rq->ncopy, rq->nmove);
    ipc_backtrace();
    rt_fatal("ipc: %s command %u is not implemented", s->name, rq->cmd);
}

// ---- HIPC framing
static uint64_t static_addr(const uint32_t *d) {
    return d[1] | ((uint64_t)((d[0] >> 12) & 0xf) << 32) | ((uint64_t)((d[0] >> 6) & 0x3f) << 36);
}
static uint64_t buffer_addr(const uint32_t *d) {
    return d[1] | ((uint64_t)((d[2] >> 28) & 0xf) << 32) | ((uint64_t)((d[2] >> 2) & 0x3fffff) << 36);
}
static uint64_t buffer_size(const uint32_t *d) { return d[0] | ((uint64_t)((d[2] >> 24) & 0xf) << 32); }

static void parse(const uint32_t *m, IpcRequest *rq, const uint32_t **data_words, unsigned *ndata) {
    memset(rq, 0, sizeof *rq);
    rq->type = m[0] & 0xffff;
    rq->nx = (m[0] >> 16) & 0xf;
    rq->na = (m[0] >> 20) & 0xf;
    rq->nb = (m[0] >> 24) & 0xf;
    rq->nw = (m[0] >> 28) & 0xf;
    *ndata = m[1] & 0x3ff;
    unsigned recv_mode = (m[1] >> 10) & 0xf, special = m[1] >> 31;
    if (rq->nx > IPC_MAX_BUF || rq->na > IPC_MAX_BUF || rq->nb > IPC_MAX_BUF || rq->nw > IPC_MAX_BUF)
        rt_fatal("ipc: too many buffers (x%u a%u b%u w%u)", rq->nx, rq->na, rq->nb, rq->nw);
    const uint32_t *p = m + 2;
    if (special) {
        uint32_t h = *p++;
        rq->has_pid = h & 1;
        rq->ncopy = (h >> 1) & 0xf;
        rq->nmove = (h >> 5) & 0xf;
        if (rq->ncopy > 8 || rq->nmove > 8) rt_fatal("ipc: too many handles (copy %u move %u)", rq->ncopy, rq->nmove);
        if (rq->has_pid) {
            memcpy(&rq->pid, p, 8);
            p += 2;
        }
        for (unsigned i = 0; i < rq->ncopy; i++) rq->copy[i] = *p++;
        for (unsigned i = 0; i < rq->nmove; i++) rq->move[i] = *p++;
    }
    for (unsigned i = 0; i < rq->nx; i++, p += 2) rq->x[i] = (IpcBuffer){static_addr(p), p[0] >> 16, p[0] & 0x3f};
    IpcBuffer *lists[3] = {rq->a, rq->b, rq->w};
    unsigned counts[3] = {rq->na, rq->nb, rq->nw};
    for (unsigned k = 0; k < 3; k++)
        for (unsigned i = 0; i < counts[k]; i++, p += 3) lists[k][i] = (IpcBuffer){buffer_addr(p), buffer_size(p), i};
    *data_words = p;
    const uint32_t *recv = p + *ndata;
    rq->nc = recv_mode == 2 ? 1 : recv_mode > 2 ? recv_mode - 2 : 0;
    if (rq->nc > IPC_MAX_BUF) rt_fatal("ipc: %u receive buffers", rq->nc);
    for (unsigned i = 0; i < rq->nc; i++, recv += 2)
        rq->c[i] = (IpcBuffer){recv[0] | ((uint64_t)(recv[1] & 0xffff) << 32), recv[1] >> 16, i};
    if ((const uint8_t *)recv - (const uint8_t *)m > IPC_MSG_BYTES) rt_fatal("ipc: request exceeds the message buffer");
}

static void respond(uint32_t *m, int tipc, const IpcResponse *rs) {
    uint32_t out[IPC_MSG_BYTES / 4];
    memset(out, 0, sizeof out);
    unsigned special = rs->ncopy || rs->nmove;
    uint32_t *p = out + 2;
    if (special) {
        *p++ = (rs->ncopy << 1) | (rs->nmove << 5);
        for (unsigned i = 0; i < rs->ncopy; i++) *p++ = rs->copy[i];
        for (unsigned i = 0; i < rs->nmove; i++) *p++ = rs->move[i];
    }
    for (unsigned i = 0; i < rs->nxout; i++, p += 2) {
        uint64_t a = rs->xout[i].addr;
        p[0] = (rs->xout[i].index & 0x3f) | (uint32_t)(((a >> 36) & 0x3f) << 6) | (uint32_t)(((a >> 32) & 0xf) << 12) |
               (uint32_t)(rs->xout[i].size << 16);
        p[1] = (uint32_t)a;
    }
    uint8_t *words = (uint8_t *)p, *payload;
    unsigned header = tipc ? 4 : 16;
    payload = tipc ? words : (uint8_t *)out + (((words - (uint8_t *)out) + 15) & ~15);
    unsigned used = (unsigned)(payload - words) + header + rs->data_size;
    unsigned nwords = tipc ? (used + 3) / 4 : (used + 16 + 3) / 4;   // CMIF keeps alignment slack like libnx
    if ((size_t)(words - (uint8_t *)out) + nwords * 4 > IPC_MSG_BYTES) rt_fatal("ipc: response exceeds the message buffer");
    if (tipc) memcpy(payload, &rs->result, 4);
    else {
        uint32_t h[4] = {CMIF_OUT_MAGIC, 0, rs->result, 0};
        memcpy(payload, h, 16);
    }
    memcpy(payload + header, rs->data, rs->data_size);
    out[0] = (rs->nxout & 0xf) << 16;
    out[1] = (nwords & 0x3ff) | (special ? 1u << 31 : 0);
    memcpy(m, out, IPC_MSG_BYTES);
}

// CMIF control requests. Domains are not implemented: MNG boots 1.2.1 without them.
static void control(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
    switch (rq->cmd) {
    case 3: { uint16_t n = POINTER_BUFFER_SIZE; IPC_OUT(rs, n); return; }   // QueryPointerBufferSize
    case 2: case 4: rs->move[rs->nmove++] = session_clone(s); return;          // CloneCurrentObject(Ex)
    default:
        ipc_backtrace();
        rt_fatal("ipc: %s control command %u is not implemented (domains are not served)", s->name, rq->cmd);
    }
}

static void dispatch(IpcSession *s, uint32_t *m) {
    IpcRequest rq;
    const uint32_t *words;
    unsigned ndata;
    parse(m, &rq, &words, &ndata);
    if (rq.type == T_CLOSE || rq.type == T_TIPC_CLOSE) return;
    plat_inc64(&g_requests);
    IpcResponse rs;
    memset(&rs, 0, sizeof rs);
    int tipc = rq.type >= T_TIPC_BASE;
    const uint8_t *bytes = (const uint8_t *)words, *end = bytes + ndata * 4;
    if (tipc) {
        rq.cmd = rq.type - T_TIPC_BASE;
        rq.data = bytes;
        rq.data_size = (uint32_t)(end - bytes);
    } else if (rq.type == T_REQUEST || rq.type == T_REQUEST_CTX || rq.type == T_CONTROL || rq.type == T_CONTROL_CTX) {
        const uint8_t *payload = (const uint8_t *)m + (((bytes - (const uint8_t *)m) + 15) & ~15);
        uint32_t h[4];
        memcpy(h, payload, 16);
        if (h[0] != CMIF_IN_MAGIC) {
            ipc_backtrace();
            rt_fatal("ipc: %s: CMIF magic %#x (domain sessions are not served)", s->name, h[0]);
        }
        rq.cmd = h[2];
        rq.data = payload + 16;
        rq.data_size = payload + 16 <= end ? (uint32_t)(end - payload - 16) : 0;
    } else {
        fflush(stdout);
        rt_logf("ipc: %s message type %u:", s->name, rq.type);
        for (unsigned i = 0; i < 16; i++) rt_logf(" %08x", m[i]);
        rt_log_raw("\n", 1);
        ipc_backtrace();
        rt_fatal("ipc: %s message type %u is not implemented", s->name, rq.type);
    }
    if (rq.type == T_CONTROL || rq.type == T_CONTROL_CTX) control(s, &rq, &rs);
    else s->handler(s, &rq, &rs);
    if (rt_trace & RT_TRACE_IPC) {
        char d[160];
        rt_log("ipc: %s %s %u -> %#x (copy %u move %u) from %s", s->name,
               tipc ? "tipc" : rq.type == T_CONTROL || rq.type == T_CONTROL_CTX ? "control" : "cmd", rq.cmd,
               rs.result, rs.ncopy, rs.nmove, t_req ? ldr_describe(t_req->x[30], d, sizeof d) : "host");
    }
    respond(m, tipc, &rs);
}

// ---- sm: service manager (CMIF, and TIPC as the SDK's sm client speaks it since 12.0.0)
static void sm_handler(IpcSession *s, const IpcRequest *rq, IpcResponse *rs) {
    switch (rq->cmd) {
    case 0: return;   // RegisterClient / Initialize (pid)
    case 1: {         // GetServiceHandle(name)
        char name[9] = {0};
        memcpy(name, ipc_arg(rq, 0, 8), 8);
        // No service is served here: Galaxy reaches every system service through the host overrides (its SDK never
        // asks sm: for one), so a request is a named fatal.
        fflush(stdout);
        ipc_backtrace();
        rt_fatal("sm: service \"%s\" is not implemented", name);
    }
    default: ipc_unimplemented(s, rq);
    }
}

// ---- SVCs
int ipc_svc(Cpu *c, uint32_t imm) {
    uint64_t *x = c->x;
    switch (imm) {
    case 0x1F: {   // ConnectToNamedPort(x1 name -> w1 handle)
        char name[13] = {0};
        const char *p = (const char *)(uintptr_t)x[1];
        if (!p || !readable(x[1], 1)) rt_fatal("ConnectToNamedPort: name at %#llx", (unsigned long long)x[1]);
        for (int i = 0; i < 12 && p[i]; i++) name[i] = p[i];
        if (strcmp(name, "sm:")) {
            t_req = c;
            ipc_backtrace();
            rt_fatal("ConnectToNamedPort(\"%s\"): only sm: is served", name);
        }
        x[0] = 0;
        x[1] = ipc_session_new("sm:", sm_handler, NULL, NULL);
        return 1;
    }
    case 0x21: case 0x22: {   // SendSyncRequest(w0 handle) / WithUserBuffer(x0 buffer, x1 size, w2 handle)
        uint32_t h = (uint32_t)(imm == 0x21 ? x[0] : x[2]);
        IpcSession *s = kern_session_acquire(h);
        if (!s) {
            rt_log("ipc: svc %#x on %#x, not a session handle", imm, h);
            x[0] = IPC_R_BAD_HANDLE;
            return 1;
        }
        uint32_t *m = (uint32_t *)(uintptr_t)(imm == 0x21 ? c->tpidrro : x[0]);
        if (!m || (imm == 0x22 && x[1] < IPC_MSG_BYTES))
            rt_fatal("ipc: svc %#x message buffer %p size %#llx", imm, (void *)m, (unsigned long long)x[1]);
        const Cpu *outer = t_req;
        t_req = c;
        dispatch(s, m);
        t_req = outer;
        ipc_session_release(s);
        x[0] = 0;
        return 1;
    }
    case 0x15: {   // CreateTransferMemory(x1 address, x2 size, w3 permission -> w1 handle)
        if ((x[1] & 0xfff) || x[1] + x[2] < x[1] || x[1] + x[2] > RT_ADDRESS_LIMIT) {
            x[0] = R_INVALID_ADDRESS;
            return 1;
        }
        if (!x[2] || (x[2] & 0xfff)) {
            x[0] = R_INVALID_SIZE;
            return 1;
        }
        IpcTransferMemory *t = malloc(sizeof *t);
        if (!t) rt_fatal("ipc: transfer memory allocation");
        *t = (IpcTransferMemory){x[1], x[2], (uint32_t)x[3]};
        x[0] = 0;
        x[1] = kern_handle_new(KERN_TMEM, t);
        return 1;
    }
    }
    return 0;
}

// ---- --probe-ipc
// Hand-built CMIF/TIPC requests in the guest main thread's TLR go through rt_svc, the entry the lifted SVC wrappers
// use: sm: RegisterClient, QueryPointerBufferSize and a bad handle. A child process checks the unknown-service fatal.
#define PROBE_CHILD_ENV "GALAXY_PROBE_IPC_CHILD"
#define PROBE_UNKNOWN_SERVICE "lm"
#define H_CURRENT_PROCESS 0xFFFF8001u

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("  FAIL: " __VA_ARGS__); putchar('\n'); } } while (0)

typedef struct {
    unsigned type, cmd, pid, ncopy, na, nb;
    uint32_t copy[4];
    IpcBuffer a[2], b[2];
    const void *data;
    uint32_t size;
} Msg;

typedef struct {
    uint32_t result, copy[8], move[8];
    unsigned ncopy, nmove;
    const uint8_t *data;
} Reply;

static uint32_t sv(Cpu *c, uint32_t imm, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3) {
    c->x[0] = a0;
    c->x[1] = a1;
    c->x[2] = a2;
    c->x[3] = a3;
    rt_svc(c, imm, 0);
    return (uint32_t)c->x[0];
}

static uint32_t *put_buffer(uint32_t *p, IpcBuffer b) {
    p[0] = (uint32_t)b.size;
    p[1] = (uint32_t)b.addr;
    p[2] = (uint32_t)(((b.addr >> 36) & 0x3fffff) << 2) | (uint32_t)(((b.size >> 32) & 0xf) << 24) |
           (uint32_t)(((b.addr >> 32) & 0xf) << 28);
    return p + 3;
}

static void msg_build(uint32_t *m, const Msg *q) {
    memset(m, 0, IPC_MSG_BYTES);
    int tipc = q->type >= T_TIPC_BASE, special = q->pid || q->ncopy;
    m[0] = q->type | q->na << 20 | q->nb << 24;
    uint32_t *p = m + 2;
    if (special) {
        *p++ = (q->pid ? 1u : 0u) | q->ncopy << 1;
        if (q->pid) p += 2;   // the kernel fills the process id in
        for (unsigned i = 0; i < q->ncopy; i++) *p++ = q->copy[i];
    }
    for (unsigned i = 0; i < q->na; i++) p = put_buffer(p, q->a[i]);
    for (unsigned i = 0; i < q->nb; i++) p = put_buffer(p, q->b[i]);
    uint8_t *words = (uint8_t *)p;
    unsigned ndata;
    if (tipc) {
        memcpy(words, q->data, q->size);
        ndata = (q->size + 3) / 4;
    } else {
        uint8_t *payload = (uint8_t *)m + (((words - (uint8_t *)m) + 15) & ~15);
        uint32_t h[4] = {CMIF_IN_MAGIC, 0, q->cmd, 0};
        memcpy(payload, h, 16);
        if (q->size) memcpy(payload + 16, q->data, q->size);
        ndata = (16 + 16 + q->size + 3) / 4;   // libnx reserves the 16-byte alignment pad in the data size
    }
    m[1] = ndata | (special ? 1u << 31 : 0);
}

static void msg_parse(const uint32_t *m, int tipc, Reply *r) {
    memset(r, 0, sizeof *r);
    unsigned nx = (m[0] >> 16) & 0xf;
    const uint32_t *p = m + 2;
    if (m[1] >> 31) {
        uint32_t h = *p++;
        if (h & 1) p += 2;
        r->ncopy = (h >> 1) & 0xf;
        r->nmove = (h >> 5) & 0xf;
        for (unsigned i = 0; i < r->ncopy; i++) r->copy[i] = *p++;
        for (unsigned i = 0; i < r->nmove; i++) r->move[i] = *p++;
    }
    p += 2 * nx;
    if (tipc) {
        r->result = p[0];
        r->data = (const uint8_t *)(p + 1);
        return;
    }
    const uint8_t *payload = (const uint8_t *)m + ((((const uint8_t *)p - (const uint8_t *)m) + 15) & ~15);
    uint32_t h[4];
    memcpy(h, payload, 16);
    r->result = h[0] == CMIF_OUT_MAGIC ? h[2] : 0xFFFFFFFFu;
    r->data = payload + 16;
}

// One request on the TLR message buffer; the kernel result of SendSyncRequest, the service result in r->result.
static uint32_t call(Cpu *c, uint32_t h, const Msg *q, Reply *r) {
    uint32_t *m = (uint32_t *)(uintptr_t)c->tpidrro;
    msg_build(m, q);
    uint32_t k = sv(c, 0x21, h, 0, 0, 0);
    if (k) return k;
    msg_parse(m, q->type >= T_TIPC_BASE, r);
    return 0;
}

static uint32_t close_handle(Cpu *c, uint32_t h) { return sv(c, 0x16, h, 0, 0, 0); }

static uint32_t connect_sm(Cpu *c) {
    static const char port[] = "sm:";
    uint32_t r = sv(c, 0x1F, 0, (uint64_t)(uintptr_t)port, 0, 0);
    CHECK(r == 0 && c->x[1], "ConnectToNamedPort(sm:) %#x", r);
    return (uint32_t)c->x[1];
}

static uint32_t get_service(Cpu *c, uint32_t sm, const char *name, int tipc) {
    char n[8] = {0};
    memcpy(n, name, strlen(name));
    Msg q = {.type = tipc ? T_TIPC_BASE + 1 : T_REQUEST, .cmd = 1, .data = n, .size = 8};
    Reply r;
    uint32_t k = call(c, sm, &q, &r);
    CHECK(!k && !r.result && r.nmove == 1, "%s GetServiceHandle(%s): kernel %#x result %#x move %u",
          tipc ? "TIPC" : "CMIF", name, k, r.result, r.nmove);
    return r.nmove ? r.move[0] : 0;
}

static void probe_main(Cpu *c) {
    Reply r;
    uint32_t sm = connect_sm(c);
    Msg reg = {.type = T_REQUEST, .cmd = 0, .pid = 1, .data = (const uint64_t[]){0}, .size = 8};
    uint32_t k = call(c, sm, &reg, &r);
    CHECK(!k && !r.result, "sm: RegisterClient: kernel %#x result %#x", k, r.result);
    printf("sm: connected, RegisterClient ok\n");
    Msg qpb = {.type = T_CONTROL, .cmd = 3};
    k = call(c, sm, &qpb, &r);
    uint16_t pbs = 0;
    if (!k && !r.result) memcpy(&pbs, r.data, 2);
    CHECK(pbs == POINTER_BUFFER_SIZE, "QueryPointerBufferSize %#x", pbs);
    CHECK(sv(c, 0x21, 0x0fff, 0, 0, 0) == IPC_R_BAD_HANDLE, "SendSyncRequest on a bad handle");
    CHECK(!close_handle(c, sm), "close sm:");
    printf("sessions alive at the end: %ld, released %llu\n", ipc_sessions_live(),
           (unsigned long long)ipc_sessions_released());
    CHECK(ipc_sessions_live() == 0, "sessions leaked");
}

static void child_main(Cpu *c) {
    uint32_t sm = connect_sm(c);
    get_service(c, sm, PROBE_UNKNOWN_SERVICE, 0);
    printf("child: GetServiceHandle(%s) returned\n", PROBE_UNKNOWN_SERVICE);
}

// Re-run this executable with the same arguments and PROBE_CHILD_ENV set; it must stop with the named fatal.
static void probe_unknown_service(void) {
    static char out[65536];
    int code = plat_run_self(PROBE_CHILD_ENV, "1", out, sizeof out, 30000);
    if (code < 0) rt_fatal("probe-ipc: cannot start the child");
    const char *want = "FATAL: sm: service \"" PROBE_UNKNOWN_SERVICE "\" is not implemented";
    const char *line = strstr(out, want);
    printf("child GetServiceHandle(%s): exit code %d, %s\n", PROBE_UNKNOWN_SERVICE, code,
           line ? "named fatal seen" : "named fatal MISSING");
    if (line) printf("  child: %.*s\n", (int)strcspn(line, "\r\n"), line);
    CHECK(code == 70 && line, "unknown service fatal (child output: %s)", out);
}

int probe_ipc(void) {
    if (getenv(PROBE_CHILD_ENV)) {
        kern_run_on_guest_main(child_main);
        return 0;
    }
    ldr_load(rt_config()->exefs);
    kern_run_on_guest_main(probe_main);
    probe_unknown_service();
    RtStats s = rt_stats();
    printf("stats: %llu SVCs, %llu threads, %llu host calls\n", (unsigned long long)s.svcs,
           (unsigned long long)s.threads, (unsigned long long)s.host_calls);
    if (failures) {
        printf("probe-ipc: FAILED (%d failures)\n", failures);
        return 1;
    }
    printf("probe-ipc: passed\n");
    return 0;
}

// ---- --probe-ipc-lifetime: no modules or audio device needed
typedef struct {
    PlatEvent entered, proceed;
    Cpu cpu;
    _Alignas(16) uint32_t message[IPC_MSG_BYTES / 4];
    uint32_t handle, svc;
    volatile int32_t closes;
    int reply_before_close, handled;
} LifetimeProbe;

static void lifetime_closed(void *state) {
    LifetimeProbe *p = state;
    // Re-enter the handle table: a service's close callback must run without the kernel lock held.
    kern_handle_get(0x0fff, KERN_SESSION);
    p->reply_before_close = p->message[4] == CMIF_OUT_MAGIC && p->message[6] == 0 &&
                            p->message[8] == 0xc0decafeu;
    plat_inc32(&p->closes);
}

static void lifetime_handler(IpcSession *session, const IpcRequest *rq, IpcResponse *rs) {
    LifetimeProbe *p = session->state;
    (void)rq;
    plat_event_set(&p->entered);
    plat_event_wait(&p->proceed);
    // State belongs to the probe until its worker is joined, not to the session's close callback.
    uint32_t value = 0xc0decafeu;
    IPC_OUT(rs, value);
}

static int lifetime_send(Cpu *c, unsigned svc, uint32_t handle, uint32_t *message) {
    c->tpidrro = (uint64_t)(uintptr_t)message;
    c->x[0] = svc == 0x21 ? handle : (uint64_t)(uintptr_t)message;
    c->x[1] = IPC_MSG_BYTES;
    c->x[2] = handle;
    return ipc_svc(c, svc);
}

static void lifetime_request(void *state) {
    LifetimeProbe *p = state;
    p->handled = lifetime_send(&p->cpu, p->svc, p->handle, p->message);
}

int probe_ipc_lifetime(void) {
    int before = failures;
    unsigned trace = rt_trace;
    // The negative control detects premature destruction without following the dangling session in trace output.
    rt_trace = 0;
    for (unsigned svc = 0x21; svc <= 0x22; svc++) {
        LifetimeProbe p = {0};
        plat_event_init(&p.entered, 1, 0);
        plat_event_init(&p.proceed, 1, 0);
        long live = ipc_sessions_live();
        uint64_t released = ipc_sessions_released();
        uint32_t original = ipc_session_new("lifetime probe", lifetime_handler, &p, lifetime_closed);
        Cpu control_cpu = {0};
        _Alignas(16) uint32_t control_message[IPC_MSG_BYTES / 4];
        Msg clone = {.type = T_CONTROL, .cmd = svc == 0x21 ? 2 : 4};
        msg_build(control_message, &clone);
        int handled = lifetime_send(&control_cpu, svc, original, control_message);
        Reply reply;
        msg_parse(control_message, 0, &reply);
        CHECK(handled && !control_cpu.x[0] && !reply.result && reply.nmove == 1,
              "svc %#x CloneCurrentObject", svc);
        if (!reply.nmove) rt_fatal("probe-ipc-lifetime: no cloned handle");
        p.handle = reply.move[0];
        p.svc = svc;
        kern_handle_close(original);
        CHECK(!plat_cas32(&p.closes, 0, 0), "clone did not retain its session");
        Msg request = {.type = T_REQUEST, .cmd = 0};
        msg_build(p.message, &request);
        PlatThread *worker = plat_thread_new(lifetime_request, &p, "ipc lifetime");
        if (!worker) rt_fatal("probe-ipc-lifetime: cannot start worker");
        if (!plat_event_wait_ns(&p.entered, 10000000000ull))
            rt_fatal("probe-ipc-lifetime: handler did not enter");
        kern_handle_close(p.handle);
        CHECK(!plat_cas32(&p.closes, 0, 0) && ipc_sessions_live() == live + 1 &&
              ipc_sessions_released() == released, "svc %#x last close destroyed an in-flight session", svc);
        msg_build(control_message, &clone);
        handled = lifetime_send(&control_cpu, svc, p.handle, control_message);
        CHECK(handled && control_cpu.x[0] == IPC_R_BAD_HANDLE,
              "svc %#x accepts a closed handle while its old request remains active", svc);
        plat_event_set(&p.proceed);
        if (!plat_thread_join_ns(worker, 10000000000ull))
            rt_fatal("probe-ipc-lifetime: worker did not finish");
        msg_parse(p.message, 0, &reply);
        uint32_t value = 0;
        if (!reply.result) memcpy(&value, reply.data, sizeof value);
        CHECK(p.handled && !p.cpu.x[0] && !reply.result && value == 0xc0decafeu,
              "svc %#x lost its in-flight response", svc);
        CHECK(plat_cas32(&p.closes, 0, 0) == 1 && p.reply_before_close && ipc_sessions_live() == live &&
              ipc_sessions_released() == released + 1, "svc %#x final request did not release exactly once after replying", svc);

        // Close-message early returns must also release their temporary request reference.
        LifetimeProbe close = {0};
        uint32_t handle = ipc_session_new("close probe", lifetime_handler, &close, lifetime_closed);
        close.message[0] = svc == 0x21 ? T_CLOSE : T_TIPC_CLOSE;
        handled = lifetime_send(&close.cpu, svc, handle, close.message);
        CHECK(handled && !close.cpu.x[0] && !plat_cas32(&close.closes, 0, 0), "svc %#x close message", svc);
        kern_handle_close(handle);
        CHECK(plat_cas32(&close.closes, 0, 0) == 1 && ipc_sessions_live() == live &&
              ipc_sessions_released() == released + 2, "svc %#x close message leaked a reference", svc);
        printf("ipc lifetime: svc %#x last-close, clone, invalid handle and close-message checks complete\n", svc);
    }
    rt_trace = trace;
    printf("probe-ipc-lifetime: %s (%d failures)\n", failures == before ? "passed" : "FAILED", failures - before);
    return failures != before;
}
