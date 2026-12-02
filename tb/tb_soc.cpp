// tb_soc: the whole chip (vdbg_core: analyzer SoC + DUT + debug + capture) with the real firmware images.
//   - host UART: bit-level serial at the baud rate the firmware programs; bytes from/to a TCP client
//     (vdbg_gui / vdbg.py with port socket://localhost:PORT), or from a --send string
//   - LCD: 480 x 272 frames rebuilt from the RGB interface; dumped as PPM on request
//   - keys: a script of "frame mask frames" holds (mask bit 0 S1, 1 S2, 2 S3)
// usage: tb_soc [--frames N] [--port P] [--ppm PREFIX] [--every K] [--keys "f:m:n,f:m:n"] [--send "text"]
//               [--send-at F] [--cmd F:text]... [--dip D] [--echo] [--stats]
#include "Vvdbg_core.h"
#include "Vvdbg_core___024root.h"
#include "verilated.h"
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

static Vvdbg_core *t;
static uint64_t cyc;

// ---------------- TCP ----------------
static int lfd = -1, cfd = -1;
static void net_listen(int port) {
  lfd = socket(AF_INET, SOCK_STREAM, 0);
  int one = 1;
  setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  sockaddr_in a{};
  a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(lfd, (sockaddr *)&a, sizeof a) || listen(lfd, 1)) { perror("tb_soc: bind"); exit(1); }
  fcntl(lfd, F_SETFL, O_NONBLOCK);
  fprintf(stderr, "tb_soc: host UART on socket://localhost:%d\n", port);
}
static void net_poll(std::deque<uint8_t> &rxq) {
  if (lfd < 0) return;
  if (cfd < 0) {
    cfd = accept(lfd, 0, 0);
    if (cfd >= 0) { fcntl(cfd, F_SETFL, O_NONBLOCK); int one = 1; setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one); fprintf(stderr, "tb_soc: client connected\n"); }
    return;
  }
  uint8_t b[4096];
  ssize_t n = recv(cfd, b, sizeof b, 0);
  if (n > 0) for (ssize_t i = 0; i < n; i++) rxq.push_back(b[i]);
  else if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) { close(cfd); cfd = -1; fprintf(stderr, "tb_soc: client left\n"); }
}
static std::string txpend;
static void net_send(uint8_t c) { txpend.push_back((char)c); }
static void net_flush() {
  if (cfd >= 0 && !txpend.empty()) {
    ssize_t n = send(cfd, txpend.data(), txpend.size(), MSG_NOSIGNAL);
    if (n > 0) txpend.erase(0, (size_t)n);
  } else if (cfd < 0 && txpend.size() > (1 << 20)) txpend.clear();
}

// ---------------- UART line models ----------------
struct UartRx {                      // decodes the FPGA's uart_tx
  int st = 0; uint32_t cnt = 0, bit = 0; uint8_t sh = 0;
  bool step(int line, uint32_t baud, uint8_t &out) {
    if (st == 0) { if (!line) { st = 1; cnt = baud / 2; bit = 0; } return false; }
    if (cnt) { cnt--; return false; }
    cnt = baud - 1;
    if (bit == 0) { if (line) st = 0; bit++; return false; }
    if (bit <= 8) { sh = (uint8_t)((sh >> 1) | (line ? 0x80 : 0)); bit++; return false; }
    st = 0; out = sh; return true;
  }
};
struct UartTx {                      // drives the FPGA's uart_rx
  int bits = 0; uint32_t cnt = 0; uint16_t sh = 0x3FF;
  int step(std::deque<uint8_t> &q, uint32_t baud) {
    if (bits == 0) {
      if (q.empty()) return 1;
      sh = (uint16_t)(0x200 | (q.front() << 1)); q.pop_front(); bits = 10; cnt = baud;
    }
    int line = sh & 1;
    if (--cnt == 0) { sh >>= 1; bits--; cnt = baud; }
    return line;
  }
};

// ---------------- LCD ----------------
static std::vector<uint16_t> fb(480 * 272);
static int px, py, plast_clk, plast_vs = 1, plast_de, frames;
static void write_ppm(const char *path) {
  FILE *f = fopen(path, "wb");
  fprintf(f, "P6\n480 272\n255\n");
  for (int i = 0; i < 480 * 272; i++) {
    uint16_t c = fb[i];
    uint8_t rgb[3] = {(uint8_t)(((c >> 11) & 31) * 255 / 31), (uint8_t)(((c >> 5) & 63) * 255 / 63), (uint8_t)((c & 31) * 255 / 31)};
    fwrite(rgb, 1, 3, f);
  }
  fclose(f);
}

int main(int argc, char **argv) {
  Verilated::commandArgs(argc, argv);
  long nframes = 60; int port = -1, every = 0, dip = 0, echo = 0, stats = 0; long send_at = 40;
  const char *ppm = 0; std::string keys, send;
  std::vector<std::pair<long, std::string>> cmds;          // --cmd F:text (text sent at frame F, \r added)
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    auto nx = [&]() { return i + 1 < argc ? argv[++i] : (char *)""; };
    if (a == "--frames") nframes = atol(nx());
    else if (a == "--port") port = atoi(nx());
    else if (a == "--ppm") ppm = nx();
    else if (a == "--every") every = atoi(nx());
    else if (a == "--keys") keys = nx();
    else if (a == "--send") send = nx();
    else if (a == "--send-at") send_at = atol(nx());
    else if (a == "--dip") dip = (int)strtol(nx(), 0, 0);
    else if (a == "--echo") echo = 1;
    else if (a == "--stats") stats = 1;
    else if (a == "--cmd") { std::string c = nx(); size_t k = c.find(':'); if (k != std::string::npos) cmds.push_back({atol(c.substr(0, k).c_str()), c.substr(k + 1) + "\r"}); }
  }
  for (size_t p; (p = send.find("\\n")) != std::string::npos;) send.replace(p, 2, "\n");
  for (size_t p; (p = send.find("\\r")) != std::string::npos;) send.replace(p, 2, "\r");
  struct Hold { long f; int m; long n; };
  std::vector<Hold> holds;
  for (size_t p = 0; p < keys.size();) {
    long f; int m; long n; int used = 0;
    if (sscanf(keys.c_str() + p, "%ld:%i:%ld%n", &f, &m, &n, &used) == 3) holds.push_back({f, m, n});
    p = keys.find(',', p); if (p == std::string::npos) break; p++;
  }
  if (port > 0) net_listen(port);
  uint32_t stack_floor = getenv("BSS_END") ? (uint32_t)strtoul(getenv("BSS_END"), 0, 0) : 0xFFFFFFFFu, stack_low = 0xFFFFFFFFu;
  const char *prof = getenv("PROFILE");               // PC histogram of the analyzer CPU (tools/profile.py)
  std::vector<uint32_t> hist(prof ? 65536 / 2 : 0);

  t = new Vvdbg_core;
  t->clk = 0; t->clk_gpu = 0; t->gpu_ok = 1; t->rst_n = 0; t->keys_n = 7; t->dip = (uint8_t)dip; t->uart_rx = 1; t->eval();
  std::deque<uint8_t> rxq;
  UartRx urx; UartTx utx;
  std::string line;
  long frame_cyc0 = 0;
  while (frames < nframes && !Verilated::gotFinish()) {
    if (cyc == 20) t->rst_n = 1;
    uint32_t baud = t->rootp->vdbg_core__DOT__u_la__DOT__u_uart__DOT__baud;
    if (baud < 4) baud = 234;
    // keys for this frame
    int km = 0;
    for (auto &h : holds) if (frames >= h.f && frames < h.f + h.n) km |= h.m;
    t->keys_n = (uint8_t)(~km & 7);
    t->uart_rx = (uint8_t)utx.step(rxq, baud);
    // one 27 MHz system clock = two 54 MHz renderer clocks, rising edges aligned
    t->clk = 1; t->clk_gpu = 1; t->eval();
    t->clk_gpu = 0; t->eval();
    t->clk = 0; t->clk_gpu = 1; t->eval();
    t->clk_gpu = 0; t->eval();
    cyc++;
    if (getenv("BUS") && cyc < (uint64_t)atol(getenv("BUS")) && t->la_bus_xfer) printf("%llu %c %08x%s\n", (unsigned long long)cyc, t->la_bus_instr ? 'I' : 'D', t->la_bus_addr, t->la_trap ? " TRAP" : "");
    uint8_t b;
    if (urx.step(t->uart_tx, baud, b)) {
      if (port > 0) net_send(b);
      if (echo || port <= 0) { if (b == '\n') { printf("host< %s\n", line.c_str()); line.clear(); } else if (b >= 32 && b < 127) line.push_back((char)b); else if (b != '\r') { char h[8]; snprintf(h, sizeof h, "<%02x>", b); line += h; } }
    }
    // LCD pixels on rising lcd_clk
    if (t->lcd_clk && !plast_clk) {
      if (t->lcd_de) { if (px < 480 && py < 272) fb[py * 480 + px] = t->lcd_rgb; px++; }
      else if (plast_de) { px = 0; py++; }
      plast_de = t->lcd_de;
    }
    plast_clk = t->lcd_clk;
    if (!t->lcd_vs && plast_vs) {              // frame start
      if (py >= 272) {
        if (ppm && (every ? frames % every == 0 : frames == nframes - 1)) { char p[512]; snprintf(p, sizeof p, "%s%04d.ppm", ppm, frames); write_ppm(p); }
        if (stats) fprintf(stderr, "frame %d: %ld clocks, line max %u clocks, late lines %u\n", frames, (long)(cyc - frame_cyc0),
                           (unsigned)t->rootp->vdbg_core__DOT__u_la__DOT__u_gpu__DOT__stat_max,
                           (unsigned)t->rootp->vdbg_core__DOT__u_la__DOT__u_gpu__DOT__stat_over);
        frames++;
        frame_cyc0 = (long)cyc;
        if (frames == send_at && !send.empty()) for (char c : send) rxq.push_back((uint8_t)c);
        for (auto &c : cmds) if (c.first == frames) for (char ch : c.second) rxq.push_back((uint8_t)ch);
      }
      px = 0; py = 0;
    }
    plast_vs = t->lcd_vs;
    if ((cyc & 1023) == 0) { net_poll(rxq); net_flush(); }
    if (prof && t->rootp->vdbg_core__DOT__u_la__DOT__prof_fetch) hist[(t->rootp->vdbg_core__DOT__u_la__DOT__prof_pc & 0xFFFF) >> 1]++;
    if (t->rootp->vdbg_core__DOT__u_la__DOT__prof_wr) {      // lowest RAM write: the deepest stack use
      uint32_t wa = t->rootp->vdbg_core__DOT__u_la__DOT__prof_pc;
      if (wa >= stack_floor && wa < stack_low) stack_low = wa;
    }
  }
  if (!line.empty()) printf("host< %s\n", line.c_str());
  printf("tb_soc: %d frames, %llu clocks\n", frames, (unsigned long long)cyc);
  if (stack_low != 0xFFFFFFFFu) printf("tb_soc: deepest stack write 0x%x, %u bytes above the end of .bss\n", stack_low, stack_low - stack_floor);
  if (prof) { FILE *f = fopen(prof, "w"); for (size_t i = 0; i < hist.size(); i++) if (hist[i]) fprintf(f, "%x %u\n", (unsigned)(2 * i), hist[i]); fclose(f); }
  delete t;
  return 0;
}
