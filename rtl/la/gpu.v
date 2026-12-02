/*
 * gpu - display-list scan-line renderer and LCD timing (480 x 272, 9 MHz pixel clock from its 54 MHz clock)
 * From Sat Signal Lab; Verilog_Debugger removes IMAGE and the large font, adds the mono font, 12 x 12 icons
 * and the WAVE command (digital waveform rows from transition lists).   SPDX-License-Identifier: MIT
 *
 * While the LCD shows line v from one line buffer, the renderer draws line v+1 into the other: it walks
 * the command list of the current bank in order and blends every command that covers the line, one pixel
 * per clock. A displayed pixel is replaced by the background colour as it is read. A line has 3120 clocks.
 * Command format: fw_la/gpu.h. Bit-exact with host/raster.c.
 *
 * Pixel paths (all end in the same blend stage, read-modify-write of the line buffer):
 *   SHAPE        x -> |dx| -> dx^2 -> (r+1)^2 - d^2 -> * 1/r -> alpha -> * opacity (rounded rectangles)
 *   TEXT / ICON  glyph ROM (small font and icons 2 bits, mono font 1 bit) -> alpha -> * opacity
 *   WAVE         transition list in gdata -> lit / not lit -> opacity (colour or X colour)
 * Sat Signal Lab's ARC and SPAN commands are not used by this firmware and are skipped (op 2, 5, 6).
 */
`default_nettype none

module gpu (
    input  wire         clk,
    input  wire         rst_n,
    output wire [8:0]   dl_addr,        // {bank, command}
    input  wire [127:0] dl_data,        // registered read, one clock
    output wire [10:0]  gd_addr,        // {bank, word}
    input  wire [31:0]  gd_data,        // registered read, one clock
    input  wire         bank_sel,       // bank to use from the next frame on
    input  wire [15:0]  bg,
    output reg  [31:0]  frame_cnt,
    output wire         bank_cur,       // bank shown in the current frame
    output reg  [15:0]  stat_max /*verilator public_flat_rd*/,       // most clocks a line needed
    output reg  [15:0]  stat_over /*verilator public_flat_rd*/,      // lines that did not finish in time
    output reg          lcd_clk,
    output reg          lcd_de,
    output reg          lcd_hs,
    output reg          lcd_vs,
    output reg  [15:0]  lcd_rgb
);

  // ================================================================
  // LCD timing: 520 x 300 pixel clocks, a pixel = 6 clocks
  // ================================================================
  reg [2:0] pe;
  reg [9:0] h, v;
  wire line_go = (pe == 3'd5) && (h == 10'd519);
  wire [9:0] vn = (v == 10'd299) ? 10'd0 : v + 10'd1;
  always @(posedge clk) begin
    if (!rst_n) begin
      pe <= 3'd0; h <= 10'd0; v <= 10'd0; lcd_clk <= 1'b0;
    end else begin
      pe <= (pe == 3'd5) ? 3'd0 : pe + 3'd1;
      if (pe == 3'd5) begin
        h <= (h == 10'd519) ? 10'd0 : h + 10'd1;
        if (h == 10'd519) v <= vn;
      end
      if (pe == 3'd5) lcd_clk <= 1'b1;
      if (pe == 3'd2) lcd_clk <= 1'b0;
    end
  end

  // ================================================================
  // line buffers
  // ================================================================
  wire        db = v[0];
  reg  [15:0] lb0 [0:511];
  reg  [15:0] lb1 [0:511];
  reg  [15:0] lb0_q, lb1_q;
  wire [8:0]  disp_ra = h[8:0];
  wire        disp_we = (pe == 3'd3) && (h < 10'd480) && (v < 10'd272);
  wire [8:0]  rd_ra;
  reg         wr_we;
  reg  [8:0]  wr_wa;
  reg  [15:0] wr_wd;
  wire [8:0]  ra0 = db ? rd_ra : disp_ra;
  wire [8:0]  ra1 = db ? disp_ra : rd_ra;
  wire        we0 = db ? wr_we : disp_we;
  wire        we1 = db ? disp_we : wr_we;
  wire [8:0]  wa0 = db ? wr_wa : disp_ra;
  wire [8:0]  wa1 = db ? disp_ra : wr_wa;
  wire [15:0] wd0 = db ? wr_wd : bg;
  wire [15:0] wd1 = db ? bg : wr_wd;
  always @(posedge clk) begin
    lb0_q <= lb0[ra0];
    lb1_q <= lb1[ra1];
    if (we0) lb0[wa0] <= wd0;
    if (we1) lb1[wa1] <= wd1;
  end
  wire [15:0] disp_q = db ? lb1_q : lb0_q;
  wire [15:0] rend_q = db ? lb0_q : lb1_q;

  reg [15:0] pix_q;
  wire       de_now = (h < 10'd480) && (v < 10'd272);
  always @(posedge clk) begin
    if (pe == 3'd3) pix_q <= disp_q;
    if (pe == 3'd5) begin
      lcd_rgb <= de_now ? pix_q : 16'd0;
      lcd_de  <= de_now;
      lcd_hs  <= !((h >= 10'd493) && (h <= 10'd496));
      lcd_vs  <= !((v >= 10'd281) && (v <= 10'd284));
    end
    if (!rst_n) begin
      lcd_de <= 1'b0; lcd_hs <= 1'b1; lcd_vs <= 1'b1;
    end
  end

  // ================================================================
  // ROMs (tools/gen_assets.py, tools/gen_init.py)
  // ================================================================
  localparam FS_H = 12, FS_W = 9, FM_H = 11, IC = 12;
  // glyph ROM, 16384 entries of 2 bits (two block RAMs): the small font (2 bits per pixel), the 20 icons
  // (2 bits per pixel) from GLYPH_IC, the mono font (1 bit per pixel, two pixels per entry) from GLYPH_M
  localparam [13:0] GLYPH_IC = 14'd10368, GLYPH_M = 14'd13248;
  reg [1:0]  font_s [0:16383];
  (* ram_style = "logic" *) reg [3:0]  widths [0:95];
  (* ram_style = "logic" *) reg [15:0] rec    [0:255];
  initial begin
`include "init_font_s.vh"
`include "init_widths.vh"
`include "init_rec.vh"
  end

  // ================================================================
  // renderer state
  // ================================================================
  localparam [3:0] R_IDLE = 4'd0, R_REFETCH = 4'd1, R_DEC = 4'd2, R_SET0 = 4'd3, R_SET1 = 4'd4, R_RUN = 4'd5,
                   R_TFETCH = 4'd6, R_TGET = 4'd7, R_TPIX = 4'd8, R_FLUSH = 4'd9, R_WREQ = 4'd10, R_WGET = 4'd11,
                   R_WRUN = 4'd12;
  localparam integer FLUSH = 12;

  reg  [3:0]  st;
  reg         bank_l;
  reg  [8:0]  ry;
  reg  [7:0]  ci;
  reg  [15:0] lclk;
  reg  [3:0]  dcnt;

  assign bank_cur = bank_l;
  assign dl_addr = {bank_l, (st == R_DEC) ? ci + 8'd1 : ci};

  wire [3:0]  q_op = dl_data[31:28];
  wire [8:0]  q_y0 = dl_data[27:19], q_y1 = dl_data[18:10], q_x0 = dl_data[9:1];
  wire [8:0]  q_x1 = dl_data[63:55];
  wire [63:0] q_p  = dl_data[127:64];
  wire        q_active = (ry >= q_y0) && (ry <= q_y1);

  reg  [3:0]  op;
  reg  [8:0]  x0, x1, y0, y1;
  reg  [4:0]  opa;
  reg  [15:0] col;
  reg  [63:0] p;

  // shape / arc parameters
  wire        is_arc = 1'b0;                   // ARC and SPAN are not used by this firmware: skipped
  wire [10:0] cx = p[10:0];
  wire [9:0]  cy = p[20:11];
  wire [9:0]  ex = is_arc ? 10'd0 : p[30:21];
  wire [9:0]  ey = is_arc ? 10'd0 : p[40:31];
  wire [7:0]  r  = is_arc ? {1'b0, p[27:21]} : p[48:41];
  wire [7:0]  t  = is_arc ? {1'b0, p[34:28]} : p[56:49];
  wire        big = p[35];
  wire signed [7:0] sxv = $signed(p[42:36]), syv = $signed(p[49:43]), exv = $signed(p[56:50]), eyv = $signed(p[63:57]);
  wire [7:0]  ri = r - t;

  // text / icon / span / wave parameters
  wire [11:0] t_addr = p[11:0];
  wire [6:0]  t_len = p[18:12];
  wire        t_mono = (p[20:19] == 2'd2);
  wire [4:0]  ic_idx = p[4:0];
  wire [9:0]  s_addr = p[9:0];
  wire        s_fill = p[10];
  wire [9:0]  w_list = p[9:0];
  wire [8:0]  w_n = p[18:10];
  wire        w_bus = p[19];
  wire [4:0]  w_slope = p[24:20];
  wire        w_hatch = p[25];
  wire [15:0] w_xcol = p[47:32];

  reg  [7:0]  dy;
  reg  [16:0] dy2;
  reg  [16:0] ro2, ri2;
  reg  [15:0] rec_o, rec_i;
  reg  [7:0]  rec_a0, rec_a1;
  reg  [15:0] rec_q0, rec_q1;
  always @(posedge clk) begin
    rec_q0 <= rec[rec_a0];
    rec_q1 <= rec[rec_a1];
  end
  reg signed [21:0] c1, c2;
  reg  [4:0]  row;

  wire [9:0]  py  = {ry, 1'b1};
  wire signed [11:0] dys = $signed({2'b00, py}) - $signed({2'b00, cy});
  wire [11:0] ady = dys[11] ? -dys : dys;
  wire signed [12:0] dye = $signed({1'b0, ady}) - $signed({3'b000, ey});
  wire signed [11:0] dxs0 = $signed({2'b00, x0, 1'b1}) - $signed({1'b0, cx});

  reg  [8:0]  xr;
  reg  [6:0]  tk;
  reg  [8:0]  txc;
  reg  [4:0]  tcol, tw;
  reg  [6:0]  tg;
  wire [11:0] tbyte = t_addr + {5'd0, tk};
  wire [9:0]  sj = s_addr + {1'b0, xr - x0};
  wire [8:0]  dyr = ry - y0;

  // wave state
  reg  [9:0]  w_ei;                            // index of the next entry to load
  reg         w_phase;                         // 0: loading cur, 1: loading nxt
  reg  [8:0]  w_cx, w_nx;                      // x of the current segment and of the next transition
  reg  [1:0]  w_ck, w_nk, w_pk;                // kinds: current, next, previous
  reg         w_cd, w_nd, w_first, w_hasn;
  reg  [8:0]  w_ytop, w_ybot, w_ady;
  reg  [4:0]  w_s;
  wire [9:0]  w_word = w_list + {1'b0, w_ei[9:1]};

  assign gd_addr = {bank_l, (op == 4'd5) ? sj : (op == 4'd7) ? w_word : tbyte[11:2]};

  // ---------------- issue registers (stage 0) ----------------
  reg         s0_v;
  reg  [8:0]  s0_x;
  reg signed [21:0] s0_c1, s0_c2;
  reg  [10:0] s0_cx;
  reg  [9:0]  s0_ex;
  reg         s0_arc, s0_big, s0_t;
  reg  [16:0] s0_dy2, s0_ro2, s0_ri2;
  reg  [15:0] s0_rco, s0_rci;
  reg  [4:0]  s0_opa;
  reg  [15:0] s0_col;
  reg         g0_v;
  reg  [8:0]  g0_x;
  reg  [1:0]  g0_sel;                          // 0 small font, 1 mono font, 2 icon, 3 nothing
  reg  [2:0]  g0_bit;
  reg  [4:0]  g0_opa;
  reg  [15:0] g0_col;
  reg         n0_v;
  reg  [8:0]  n0_x;
  reg  [4:0]  n0_opa;
  reg  [15:0] n0_col;
  reg         n0_fill;
  reg  [8:0]  n0_bot;
  reg         w0_v;
  reg  [8:0]  w0_x;
  reg  [4:0]  w0_opa;
  reg  [15:0] w0_col;

  // glyph ROM addresses (registered read -> data in the next clock)
  wire [10:0] gs_row = tg * FS_H + {6'd0, row};
  wire [14:0] gs_a = gs_row * FS_W + {10'd0, tcol};
  wire [6:0]  tg_m = (tg == 7'd95) ? 7'd0 : tg;                       // no degree sign in the mono font
  wire [12:0] gm_p = {tg_m, 6'd0} + {5'd0, tg_m, 1'b0} + {6'd0, row, 2'b00} + {7'd0, row, 1'b0} + {8'd0, tcol};
  wire [12:0] ic_a = ({8'd0, ic_idx} * IC + {8'd0, row}) * IC + {8'd0, tcol};
  wire [13:0] gl_a = (op == 4'd4) ? GLYPH_IC + {1'b0, ic_a} : t_mono ? GLYPH_M + {2'd0, gm_p[12:1]} : gs_a[13:0];
  reg  [1:0]  fs_q;
  always @(posedge clk) begin
    fs_q <= font_s[gl_a];
  end

  // ---------------- shape pipeline S1..S6 ----------------
  reg         s1_v, s2_v, s3_v, s4_v, s5_v, s6_v;
  reg  [8:0]  s1_x, s2_x, s3_x, s4_x, s5_x, s6_x;
  reg         s1_in, s2_in, s3_in, s4_in;
  reg  [7:0]  s1_dx;
  reg  [16:0] s2_dx2;
  reg signed [18:0] s3_do, s3_di;
  reg  [31:0] s4_mo, s4_mi;
  reg  [4:0]  s5_a, s6_a;
  reg  [16:0] s1_dy2, s1_ro2, s1_ri2, s2_dy2, s2_ro2, s2_ri2;
  reg  [15:0] s1_rco, s1_rci, s2_rco, s2_rci, s3_rco, s3_rci;
  reg         s1_t, s2_t, s3_t;
  reg  [4:0]  s1_opa, s2_opa, s3_opa, s4_opa, s5_opa;
  reg  [15:0] s1_col, s2_col, s3_col, s4_col, s5_col, s6_col;
  wire [11:0] s0_px = {2'b00, s0_x, 1'b1};
  wire signed [12:0] s0_dxs = $signed({1'b0, s0_px}) - $signed({2'b00, s0_cx});
  wire [11:0] s0_adx = s0_dxs[12] ? -s0_dxs[11:0] : s0_dxs[11:0];
  wire signed [12:0] s0_dxe = $signed({1'b0, s0_adx}) - $signed({3'b000, s0_ex});
  wire [4:0]  s4_ao = (s4_mo[31:12] > 20'd16) ? 5'd16 : s4_mo[16:12];
  wire [4:0]  s4_ai = (s4_mi[31:12] > 20'd16) ? 5'd16 : s4_mi[16:12];
  wire [9:0]  s5_m = s5_a * s5_opa;
  always @(posedge clk) begin
    s1_v <= s0_v; s1_x <= s0_x;
    s1_dx <= s0_dxe[12] ? 8'd0 : (s0_dxe > 13'sd255) ? 8'd255 : s0_dxe[7:0];
    s1_in <= !s0_arc || (s0_big ? (s0_c1 >= 0 || s0_c2 >= 0) : (s0_c1 >= 0 && s0_c2 >= 0));
    s1_dy2 <= s0_dy2; s1_ro2 <= s0_ro2; s1_ri2 <= s0_ri2; s1_rco <= s0_rco; s1_rci <= s0_rci; s1_t <= s0_t;
    s1_opa <= s0_opa; s1_col <= s0_col;
    s2_v <= s1_v; s2_x <= s1_x; s2_in <= s1_in;
    s2_dx2 <= s1_dx * s1_dx;
    s2_dy2 <= s1_dy2; s2_ro2 <= s1_ro2; s2_ri2 <= s1_ri2; s2_rco <= s1_rco; s2_rci <= s1_rci; s2_t <= s1_t;
    s2_opa <= s1_opa; s2_col <= s1_col;
    s3_v <= s2_v; s3_x <= s2_x; s3_in <= s2_in;
    s3_do <= $signed({2'b00, s2_ro2}) - $signed({2'b00, s2_dx2 + s2_dy2});
    s3_di <= $signed({2'b00, s2_ri2}) - $signed({2'b00, s2_dx2 + s2_dy2});
    s3_rco <= s2_rco; s3_rci <= s2_rci; s3_t <= s2_t; s3_opa <= s2_opa; s3_col <= s2_col;
    s4_v <= s3_v; s4_x <= s3_x; s4_in <= s3_in;
    s4_mo <= (s3_do > 0) ? s3_do[16:0] * s3_rco : 32'd0;
    s4_mi <= (s3_di > 0 && s3_t) ? s3_di[16:0] * s3_rci : 32'd0;
    s4_opa <= s3_opa; s4_col <= s3_col;
    s5_v <= s4_v; s5_x <= s4_x;
    s5_a <= !s4_in ? 5'd0 : (s4_ao > s4_ai) ? s4_ao - s4_ai : 5'd0;
    s5_opa <= s4_opa; s5_col <= s4_col;
    s6_v <= s5_v; s6_x <= s5_x;
    s6_a <= s5_m[8:4];
    s6_col <= s5_col;
    if (!rst_n) begin s1_v <= 0; s2_v <= 0; s3_v <= 0; s4_v <= 0; s5_v <= 0; s6_v <= 0; end
  end

  // ---------------- glyph / icon pipeline G1..G2 ----------------
  reg         g1_v, g2_v;
  reg  [8:0]  g1_x, g2_x;
  reg  [4:0]  g1_a, g2_a;
  reg  [15:0] g1_col, g2_col;
  wire [3:0]  g0_a4 = (g0_sel == 2'd3) ? 4'd0 : (g0_sel == 2'd1) ? (fs_q[g0_bit[0]] ? 4'd15 : 4'd0) : {fs_q, fs_q};
  wire [4:0]  g0_a16 = {1'b0, g0_a4} + {4'd0, g0_a4[3]};
  wire [9:0]  g0_m = g0_a16 * g0_opa;
  always @(posedge clk) begin
    g1_v <= g0_v; g1_x <= g0_x; g1_a <= g0_m[8:4]; g1_col <= g0_col;
    g2_v <= g1_v; g2_x <= g1_x; g2_a <= g1_a; g2_col <= g1_col;
    if (!rst_n) begin g1_v <= 0; g2_v <= 0; end
  end

  // ---------------- span pipeline N1..N2 ----------------
  reg         n1_v, n2_v;
  reg  [8:0]  n1_x, n2_x;
  reg  [4:0]  n1_a, n2_a;
  reg  [15:0] n1_col, n2_col;
  wire [15:0] n_top = {3'd0, ry, 4'd0}, n_bot = n_top + 16'd16;
  wire [15:0] n_lo = gd_data[15:0], n_hi = n0_fill ? {3'd0, n0_bot, 4'd0} : gd_data[31:16];
  wire [15:0] n_b = (n_hi < n_bot) ? n_hi : n_bot;
  wire [15:0] n_t = (n_lo > n_top) ? n_lo : n_top;
  wire signed [16:0] n_c = $signed({1'b0, n_b}) - $signed({1'b0, n_t});
  wire [4:0]  n_a = n_c[16] ? 5'd0 : (n_c > 17'sd16) ? 5'd16 : n_c[4:0];
  wire [9:0]  n_m = n_a * n0_opa;
  always @(posedge clk) begin
    n1_v <= n0_v; n1_x <= n0_x; n1_a <= n_m[8:4]; n1_col <= n0_col;
    n2_v <= n1_v; n2_x <= n1_x; n2_a <= n1_a; n2_col <= n1_col;
    if (!rst_n) begin n1_v <= 0; n2_v <= 0; end
  end

  // ---------------- wave pipeline W1..W2 ----------------
  reg         w1_v, w2_v;
  reg  [8:0]  w1_x, w2_x;
  reg  [4:0]  w1_a, w2_a;
  reg  [15:0] w1_col, w2_col;
  always @(posedge clk) begin
    w1_v <= w0_v; w1_x <= w0_x; w1_a <= w0_opa; w1_col <= w0_col;
    w2_v <= w1_v; w2_x <= w1_x; w2_a <= w1_a; w2_col <= w1_col;
    if (!rst_n) begin w1_v <= 0; w2_v <= 0; end
  end

  // ---------------- wave pixel decision ----------------
  wire [15:0] w_half = w_ei[0] ? gd_data[31:16] : gd_data[15:0];
  wire        w_ontop = (ry == w_ytop), w_onbot = (ry == w_ybot);
  wire        w_inbox = (ry >= w_ytop) && (ry <= w_ybot);
  wire [9:0]  w_d1 = {1'b0, xr} - {1'b0, w_cx};
  wire [9:0]  w_d2 = {1'b0, w_nx} - {1'b0, xr};
  wire [9:0]  w_da = w_first ? 10'h3FF : w_d1;
  wire [9:0]  w_db = w_hasn ? w_d2 : 10'h3FF;
  wire [9:0]  w_dm = (w_da < w_db) ? w_da : w_db;
  wire [1:0]  w_hx = xr[1:0] + ry[1:0];
  reg         w_lit;
  always @* begin
    if (w_ck == 2'd3)
      w_lit = w_inbox && (!w_hatch || w_hx == 2'd0 || w_ontop || w_onbot);
    else if (w_cd && xr == w_cx)
      w_lit = w_inbox;
    else if (!w_bus) begin
      if (!w_first && xr == w_cx && w_pk != w_ck) w_lit = w_inbox;
      else w_lit = (w_ck == 2'd0) ? w_onbot : w_ontop;
    end else begin
      if (w_dm < {5'd0, w_s}) w_lit = ({1'b0, w_ady} == w_dm);
      else w_lit = w_ontop || w_onbot;
    end
  end

  // ---------------- blend (read-modify-write with forwarding) ----------------
  wire        o_v = s6_v | g2_v | n2_v | w2_v;
  wire [8:0]  o_x = s6_v ? s6_x : g2_v ? g2_x : n2_v ? n2_x : w2_x;
  wire [4:0]  o_a = s6_v ? s6_a : g2_v ? g2_a : n2_v ? n2_a : w2_a;
  wire [15:0] o_col = s6_v ? s6_col : g2_v ? g2_col : n2_v ? n2_col : w2_col;
  assign rd_ra = o_x;
  reg         b1_v;
  reg  [8:0]  b1_x;
  reg  [4:0]  b1_a;
  reg  [15:0] b1_col;
  reg         w2_we;
  reg  [8:0]  w2_wa;
  reg  [15:0] w2_wd;
  wire [15:0] dst = (wr_we && wr_wa == b1_x) ? wr_wd : (w2_we && w2_wa == b1_x) ? w2_wd : rend_q;
  wire [4:0]  b1_na = 5'd16 - b1_a;
  wire [9:0]  bl_r = dst[15:11] * b1_na + b1_col[15:11] * b1_a + 10'd8;
  wire [10:0] bl_g = dst[10:5] * b1_na + b1_col[10:5] * b1_a + 11'd8;
  wire [9:0]  bl_b = dst[4:0] * b1_na + b1_col[4:0] * b1_a + 10'd8;
  always @(posedge clk) begin
    b1_v <= o_v && (o_a != 5'd0);
    b1_x <= o_x;
    b1_a <= o_a;
    b1_col <= o_col;
    wr_we <= b1_v;
    wr_wa <= b1_x;
    wr_wd <= {bl_r[8:4], bl_g[9:4], bl_b[8:4]};
    w2_we <= wr_we;
    w2_wa <= wr_wa;
    w2_wd <= wr_wd;
    if (!rst_n) begin b1_v <= 1'b0; wr_we <= 1'b0; w2_we <= 1'b0; end
  end

  // ================================================================
  // sequencer
  // ================================================================
  wire render_line = (vn < 10'd271) || (vn == 10'd299);
  wire [8:0] rn = (vn == 10'd299) ? 9'd0 : vn[8:0] + 9'd1;
  wire [7:0] gsel = (tbyte[1:0] == 2'd0) ? gd_data[7:0] : (tbyte[1:0] == 2'd1) ? gd_data[15:8] :
                    (tbyte[1:0] == 2'd2) ? gd_data[23:16] : gd_data[31:24];
  wire [6:0] gidx = (gsel > 8'd95) ? 7'd0 : gsel[6:0];
  wire [4:0] gw = t_mono ? 5'd6 : {1'b0, widths[gidx]};
  wire [4:0] t_h = t_mono ? 5'd11 : 5'd12;
  wire [8:0] w_yt = y0 + 9'd2, w_yb = y1 - 9'd2;
  wire [8:0] w_ym = (w_yt + w_yb) >> 1;
  wire [8:0] w_dy = (ry > w_ym) ? ry - w_ym : w_ym - ry;
  wire [8:0] w_hh = (w_yb - w_yt) >> 1;

  always @(posedge clk) begin
    s0_v <= 1'b0;
    g0_v <= 1'b0;
    n0_v <= 1'b0;
    w0_v <= 1'b0;
    if (st != R_IDLE) lclk <= lclk + 16'd1;
    if (!rst_n) begin
      st <= R_IDLE;
      frame_cnt <= 32'd0;
      stat_max <= 16'd0;
      stat_over <= 16'd0;
      bank_l <= 1'b0;
    end else if (line_go) begin
      if (st != R_IDLE) stat_over <= stat_over + 16'd1;
      if (vn == 10'd299) begin
        frame_cnt <= frame_cnt + 32'd1;
        bank_l <= bank_sel;
      end
      if (render_line) begin
        ry <= rn;
        ci <= 8'd0;
        lclk <= 16'd0;
        st <= R_REFETCH;
      end else begin
        st <= R_IDLE;
      end
    end else begin
      case (st)
        R_REFETCH: st <= R_DEC;
        R_DEC: begin
          if (q_op == 4'd0) begin
            st <= R_FLUSH;
            dcnt <= 4'd0;
          end else begin
            ci <= ci + 8'd1;
            if (q_active) begin
              op <= q_op; x0 <= q_x0; x1 <= q_x1; y0 <= q_y0; y1 <= q_y1;
              opa <= dl_data[54:50]; col <= dl_data[47:32]; p <= q_p;
              st <= R_SET0;
            end
          end
        end
        R_SET0: begin
          dy <= dye[12] ? 8'd0 : (dye > 13'sd255) ? 8'd255 : dye[7:0];
          rec_a0 <= r;
          rec_a1 <= ri;
          row <= ry - y0;
          xr <= x0;
          tk <= 7'd0;
          txc <= x0;
          c1 <= sxv * dys - syv * dxs0;
          c2 <= dxs0 * eyv - dys * exv;
          w_ytop <= w_yt;
          w_ybot <= w_yb;
          w_ady <= w_dy;
          w_s <= (w_slope != 5'd0) ? w_slope : (w_hh > 9'd31 ? 5'd31 : w_hh[4:0]);
          w_ei <= 10'd0;
          w_phase <= 1'b0;
          st <= R_SET1;
        end
        R_SET1: begin
          dy2 <= dy * dy;
          ro2 <= ({1'b0, r} + 9'd1) * ({1'b0, r} + 9'd1);
          ri2 <= ({1'b0, ri} + 9'd1) * ({1'b0, ri} + 9'd1);
          st <= (op == 4'd3) ? R_TFETCH : (op == 4'd4) ? R_TPIX : (op == 4'd7) ? R_WREQ : R_RUN;
          tcol <= 5'd0;
          tw <= 5'd12;
          if (op == 4'd3 && dyr >= {4'd0, t_h}) st <= R_REFETCH;
          if (op == 4'd4 && dyr >= 9'd12) st <= R_REFETCH;
          if (op == 4'd7 && w_n == 9'd0) st <= R_REFETCH;
          if (op == 4'd6 || op == 4'd2 || op == 4'd5) st <= R_REFETCH;   // IMAGE, ARC, SPAN: not in this renderer
        end
        R_RUN: begin                                   // shape, arc, span: one pixel per clock
          if (1'b0) begin
            n0_v <= 1'b1; n0_x <= xr; n0_opa <= opa; n0_col <= col; n0_fill <= s_fill; n0_bot <= y1 + 9'd1;
          end else begin
            if (xr == x0) begin rec_o <= rec_q0; rec_i <= rec_q1; end
            s0_v <= 1'b1; s0_x <= xr; s0_c1 <= c1; s0_c2 <= c2;
            s0_cx <= cx; s0_ex <= ex; s0_arc <= is_arc; s0_big <= big; s0_t <= (t != 8'd0);
            s0_dy2 <= dy2; s0_ro2 <= ro2; s0_ri2 <= ri2;
            s0_rco <= (xr == x0) ? rec_q0 : rec_o;
            s0_rci <= (xr == x0) ? rec_q1 : rec_i;
            s0_opa <= opa; s0_col <= col;
            c1 <= c1 - {{13{syv[7]}}, syv, 1'b0};
            c2 <= c2 + {{13{eyv[7]}}, eyv, 1'b0};
          end
          xr <= xr + 9'd1;
          if (xr == x1) st <= R_REFETCH;
        end
        R_TFETCH: begin
          if (tk == t_len || txc > x1) st <= R_REFETCH;
          else st <= R_TGET;
        end
        R_TGET: begin
          tg <= gidx;
          tw <= gw;
          tcol <= 5'd0;
          st <= (gw == 5'd0) ? R_TFETCH : R_TPIX;
          if (gw == 5'd0) tk <= tk + 7'd1;
        end
        R_TPIX: begin                                  // glyph ROM address presented now
          g0_v <= 1'b1;
          g0_x <= txc + {4'd0, tcol};
          g0_sel <= (op == 4'd4) ? ((ic_idx >= 5'd20) ? 2'd3 : 2'd2) : {1'b0, t_mono};   // 3: no such icon
          g0_bit <= {2'd0, gm_p[0]};                // mono: which pixel of the entry
          g0_opa <= opa;
          g0_col <= col;
          if (tcol + 5'd1 == tw || txc + {4'd0, tcol} == x1) begin
            txc <= txc + {4'd0, tw};
            tk <= tk + 7'd1;
            st <= (op == 4'd4 || txc + {4'd0, tcol} == x1) ? R_REFETCH : R_TFETCH;
          end
          tcol <= tcol + 5'd1;
        end
        R_WREQ: st <= R_WGET;                          // gdata word of entry w_ei is read now
        R_WGET: begin
          w_ei <= w_ei + 10'd1;
          if (!w_phase) begin
            w_cx <= w_half[8:0]; w_ck <= w_half[10:9]; w_cd <= w_half[11]; w_pk <= w_half[10:9];
            w_first <= 1'b1;
            w_phase <= 1'b1;
            w_hasn <= 1'b0;
            st <= (w_ei + 10'd1 < {1'b0, w_n}) ? R_WREQ : R_WRUN;
          end else begin
            w_nx <= w_half[8:0]; w_nk <= w_half[10:9]; w_nd <= w_half[11];
            w_hasn <= 1'b1;
            st <= R_WRUN;
          end
        end
        R_WRUN: begin
          w0_v <= w_lit;
          w0_x <= xr;
          w0_opa <= opa;
          w0_col <= (w_ck == 2'd3) ? w_xcol : col;
          if (xr == x1) st <= R_REFETCH;
          else begin
            xr <= xr + 9'd1;
            if (w_hasn && xr + 9'd1 >= w_nx) begin
              w_pk <= w_ck; w_cx <= w_nx; w_ck <= w_nk; w_cd <= w_nd; w_first <= 1'b0;
              w_hasn <= 1'b0;
              if (w_ei < {1'b0, w_n}) st <= R_WREQ;
            end
          end
        end
        R_FLUSH: begin
          dcnt <= dcnt + 4'd1;
          if (dcnt == FLUSH - 1) begin
            st <= R_IDLE;
            if (lclk > stat_max) stat_max <= lclk;
          end
        end
        default: st <= R_IDLE;
      endcase
    end
  end

endmodule
