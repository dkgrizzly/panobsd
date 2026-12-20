// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBSD 64-Entry MIPS-Style Software-Managed TLB MMU for Hazard3 (SPEC-001)
// Low-area Spartan-6 architecture: shared 2-cycle CAM engine, LUTRAM
// storage for {PPN, flags}, 4-entry registered micro-ITLB, and 4-entry
// registered micro-DTLB for 1-cycle D-port user hits.

`default_nettype none

module hazard3_mmu_tlb #(
    parameter integer NUM_ENTRIES = 32,
    parameter integer IDX_W       = 5
) (
    input  wire        clk,
    input  wire        rst_n,

    // M-mode CSR interface (0x7C0..0x7C7)
    input  wire [11:0] csr_addr,
    input  wire        csr_wen,
    input  wire [31:0] csr_wdata,
    output reg  [31:0] csr_rdata,

    // Fault auto-capture on committed MMU trap entry
    input  wire        fault_commit,
    input  wire [31:0] fault_va,
    input  wire [3:0]  fault_reason,
    input  wire        fault_is_write,
    input  wire        fault_is_exec,
    input  wire        fault_was_user,

    // Instruction fetch translation (fast direct / 1-entry uTLB + shared CAM miss)
    input  wire [31:0] i_va,
    input  wire        i_m_mode,
    input  wire        i_req,
    input  wire        i_miss_ack,
    output reg  [31:0] i_pa,
    output reg         i_fault,
    output reg  [3:0]  i_reason,
    output wire        i_stall,

    // Data load/store/AMO translation (1-cycle direct latch or 3-cycle CAM, registered output)
    input  wire [31:0] d_va,
    input  wire        d_m_mode,
    input  wire        d_write,
    input  wire        d_req,
    input  wire        d_consume,
    input  wire        d_abort,
    output wire [31:0] d_pa,
    output wire        d_fault,
    output wire [3:0]  d_reason,
    output wire        d_stall,

    // Busy while TLBP is resolving in shared CAM engine
    output wire        tlb_busy
);

    localparam [11:0]
        CSR_MTLB_INDEX   = 12'h7c0,
        CSR_MTLB_RANDOM  = 12'h7c1,
        CSR_MTLB_WIRED   = 12'h7c2,
        CSR_MTLB_ENTRYHI = 12'h7c3,
        CSR_MTLB_ENTRYLO = 12'h7c4,
        CSR_MTLB_CMD     = 12'h7c5,
        CSR_MTLB_CTRL    = 12'h7c6,
        CSR_MTLB_STATUS  = 12'h7c7;

    // MTLB_STATUS REASON codes
    localparam [3:0]
        REASON_NONE    = 4'd0,
        REASON_MISS    = 4'd1,
        REASON_INVALID = 4'd2,
        REASON_MOD     = 4'd3,
        REASON_PERM    = 4'd4,
        REASON_SEG     = 4'd5;

    // MTLB_CMD operations
    localparam [2:0]
        CMD_TLBR        = 3'd0,
        CMD_TLBWI       = 3'd1,
        CMD_TLBWR       = 3'd2,
        CMD_TLBP        = 3'd3,
        CMD_FLUSH_ALL   = 3'd4,
        CMD_FLUSH_ASID  = 3'd5,
        CMD_FLUSH_NONGB = 3'd6;

    // ENTRYLO flag bits: [7]=C, [6]=U, [5]=X, [4]=W, [3]=R, [2]=G, [1]=D, [0]=V
    localparam integer BIT_V = 0;
    localparam integer BIT_D = 1;
    localparam integer BIT_G = 2;
    localparam integer BIT_R = 3;
    localparam integer BIT_W = 4;
    localparam integer BIT_X = 5;
    localparam integer BIT_U = 6;
    localparam integer BIT_C = 7;

    // Shared CAM engine states and requester IDs
    localparam [1:0]
        ENG_IDLE = 2'd0,
        ENG_CMP  = 2'd1,
        ENG_READ = 2'd2;

    localparam [1:0]
        REQ_NONE  = 2'd0,
        REQ_PROBE = 2'd1,
        REQ_D     = 2'd2,
        REQ_I     = 2'd3;

    // Architected M-mode TLB CSR state
    reg [IDX_W-1:0] tlb_index;
    reg             tlb_probe_miss;
    reg [IDX_W-1:0] tlb_random;
    reg [IDX_W-1:0] tlb_wired;
    reg [19:0]      entryhi_vpn;
    reg [7:0]       entryhi_asid;
    reg [19:0]      entrylo_ppn;
    reg [7:0]       entrylo_flags;
    reg             tlb_en;
    reg [6:0]       tlb_status; // {was_user, is_exec, is_write, reason[3:0]}

    // Compact TLB tag storage in FFs, payload {ppn[19:0], flags[7:0]} in distributed LUTRAM
    reg [NUM_ENTRIES-1:0] tlb_present;
    reg [NUM_ENTRIES-1:0] tlb_g;
    reg [19:0]            tlb_vpn  [0:NUM_ENTRIES-1];
    reg [7:0]             tlb_asid [0:NUM_ENTRIES-1];
    (* ram_style = "distributed" *)
    reg [27:0]            tlb_lo_ram [0:NUM_ENTRIES-1];

    integer init_k;
    initial begin
        for (init_k = 0; init_k < NUM_ENTRIES; init_k = init_k + 1) begin
            tlb_vpn[init_k]    = 20'd0;
            tlb_asid[init_k]   = 8'd0;
            tlb_lo_ram[init_k] = 28'd0;
        end
    end

    // 4-entry Micro-ITLB (slot 0 0-cycle MRU + slots 1..3 1-cycle promote)
    reg [3:0]  utlb_i_vld;
    reg [19:0] utlb_i_vpn   [0:3];
    reg [7:0]  utlb_i_asid  [0:3];
    reg [19:0] utlb_i_ppn   [0:3];
    reg [7:0]  utlb_i_flags [0:3];
    reg        i_miss_hold;
    reg [19:0] i_miss_vpn;

    // 4-entry Micro-DTLB (1-cycle registered cache for data load/store)
    reg [3:0]  utlb_d_vld;
    reg [19:0] utlb_d_vpn   [0:3];
    reg [7:0]  utlb_d_asid  [0:3];
    reg [19:0] utlb_d_ppn   [0:3];
    reg [7:0]  utlb_d_flags [0:3];
    reg [1:0]  utlb_d_repl;

    // Registered D-port translation result
    reg        d_res_vld;
    reg [31:0] d_res_pa;
    reg        d_res_fault;
    reg [3:0]  d_res_reason;

    // Shared 2-stage CAM engine registers
    reg [1:0]             eng_state;
    reg [1:0]             eng_req_q;
    reg [19:0]            eng_vpn_q;
    reg [11:0]            eng_va_lo_q;
    reg [7:0]             eng_asid_q;
    reg                   eng_m_q;
    reg                   eng_w_q;
    reg [NUM_ENTRIES-1:0] match_vec_q;
    reg                   tlb_busy_r;

    assign tlb_busy = tlb_busy_r;

    // Decode CSR write side-effects
    wire cmd_write_now = csr_wen && (csr_addr == CSR_MTLB_CMD);
    wire cmd_tlbr_now  = cmd_write_now && (csr_wdata[2:0] == CMD_TLBR);
    wire cmd_tlbp_now  = cmd_write_now && (csr_wdata[2:0] == CMD_TLBP);
    wire tlb_write_now = cmd_write_now &&
        ((csr_wdata[2:0] == CMD_TLBWI) || (csr_wdata[2:0] == CMD_TLBWR));
    wire tlb_flush_now = cmd_write_now &&
        ((csr_wdata[2:0] == CMD_FLUSH_ALL) ||
         (csr_wdata[2:0] == CMD_FLUSH_ASID) ||
         (csr_wdata[2:0] == CMD_FLUSH_NONGB));
    wire ctrl_write_now    = csr_wen && (csr_addr == CSR_MTLB_CTRL);
    wire asid_write_now    = csr_wen && (csr_addr == CSR_MTLB_ENTRYHI);
    wire tlb_inval_now     = tlb_write_now || tlb_flush_now || ctrl_write_now || asid_write_now;

    // CSR combinatorial read
    always @(*) begin
        case (csr_addr)
            CSR_MTLB_INDEX:   csr_rdata = {tlb_probe_miss, {(31-IDX_W){1'b0}}, tlb_index};
            CSR_MTLB_RANDOM:  csr_rdata = {{(32-IDX_W){1'b0}}, tlb_random};
            CSR_MTLB_WIRED:   csr_rdata = {{(32-IDX_W){1'b0}}, tlb_wired};
            CSR_MTLB_ENTRYHI: csr_rdata = {entryhi_vpn, 4'd0, entryhi_asid};
            CSR_MTLB_ENTRYLO: csr_rdata = {entrylo_ppn, 4'd0, entrylo_flags};
            CSR_MTLB_CMD:     csr_rdata = 32'd0;
            CSR_MTLB_CTRL:    csr_rdata = {31'd0, tlb_en};
            CSR_MTLB_STATUS:  csr_rdata = {25'd0, tlb_status};
            default:          csr_rdata = 32'd0;
        endcase
    end

    // -------------------------------------------------------------------------
    // Instruction port: fast direct segment OR 0-cycle MRU micro-ITLB OR 1-cycle promote OR shared CAM
    // -------------------------------------------------------------------------
    wire i_direct = !tlb_en || (!i_m_mode && i_va[31]) || (i_m_mode && (i_va[31:30] == 2'b10));
    wire utlb_i_hit = utlb_i_vld[0] && (utlb_i_vpn[0] == i_va[31:12]) &&
                      (utlb_i_flags[0][BIT_G] || (utlb_i_asid[0] == entryhi_asid));
    wire [19:0] utlb_i_sel_ppn   = utlb_i_ppn[0];
    wire [7:0]  utlb_i_sel_flags = utlb_i_flags[0];
    wire [3:1] utlb_i_sec_match = {
        utlb_i_vld[3] && (utlb_i_vpn[3] == i_va[31:12]) && (utlb_i_flags[3][BIT_G] || (utlb_i_asid[3] == entryhi_asid)),
        utlb_i_vld[2] && (utlb_i_vpn[2] == i_va[31:12]) && (utlb_i_flags[2][BIT_G] || (utlb_i_asid[2] == entryhi_asid)),
        utlb_i_vld[1] && (utlb_i_vpn[1] == i_va[31:12]) && (utlb_i_flags[1][BIT_G] || (utlb_i_asid[1] == entryhi_asid))
    };
    wire utlb_i_sec_hit = |utlb_i_sec_match;
    wire utlb_i_promote = i_req && !i_direct && !utlb_i_hit && !i_miss_match && utlb_i_sec_hit;
    wire i_miss_match = i_miss_hold && (i_miss_vpn == i_va[31:12]);

    assign i_stall = i_req && !i_direct && !utlb_i_hit && !i_miss_match;

    always @(*) begin
        i_pa     = i_va;
        i_fault  = 1'b0;
        i_reason = REASON_NONE;
        if (tlb_en) begin
            if (!i_m_mode && i_va[31]) begin
                i_fault  = 1'b1;
                i_reason = REASON_SEG;
            end else if (i_m_mode && (i_va[31:30] == 2'b10)) begin
                if (i_va[29:27] == 3'b000) begin
                    i_pa = {5'b01000, i_va[26:0]}; // KSEG0 -> 0x4000_0000 cached DDR2
                end else if (i_va[29:27] == 3'b100) begin
                    i_pa = {5'b01000, i_va[26:0]}; // KSEG1_MEM -> 0x4000_0000 (ahb_interconnect I$ rule)
                end else if (i_va[29:24] == 6'h3F) begin
                    i_pa = {8'h00, i_va[23:0]};     // KSEG1 Boot ROM alias 0xBF00_0000 -> 0x0000_0000
                end else begin
                    i_fault  = 1'b1;
                    i_reason = REASON_SEG;
                end
            end else if (utlb_i_hit) begin
                if (!utlb_i_sel_flags[BIT_V]) begin
                    i_fault  = 1'b1;
                    i_reason = REASON_INVALID;
                end else if ((!i_m_mode && !utlb_i_sel_flags[BIT_U]) || !utlb_i_sel_flags[BIT_X]) begin
                    i_fault  = 1'b1;
                    i_reason = REASON_PERM;
                end else begin
                    i_pa = {utlb_i_sel_ppn, i_va[11:0]};
                end
            end else if (i_miss_match) begin
                i_fault  = 1'b1;
                i_reason = REASON_MISS;
            end
        end
    end

    // -------------------------------------------------------------------------
    // Data port: fully registered D-port outputs (decoupled from d_va / x_addr_sum)
    // -------------------------------------------------------------------------
    wire       d_direct = !tlb_en || (!d_m_mode && d_va[31]) || (d_m_mode && (d_va[31:30] == 2'b10));
    reg [31:0] d_direct_pa;
    reg        d_direct_fault;
    reg [3:0]  d_direct_reason;

    always @(*) begin
        d_direct_pa     = d_va;
        d_direct_fault  = 1'b0;
        d_direct_reason = REASON_NONE;
        if (tlb_en) begin
            if (!d_m_mode && d_va[31]) begin
                d_direct_fault  = 1'b1;
                d_direct_reason = REASON_SEG;
            end else if (d_m_mode && (d_va[31:30] == 2'b10)) begin
                if (d_va[29:27] == 3'b000) begin
                    d_direct_pa = {5'b01000, d_va[26:0]}; // KSEG0 -> 0x4000_0000 cached DDR2
                end else if (d_va[29:27] == 3'b100) begin
                    d_direct_pa = {5'b01100, d_va[26:0]}; // KSEG1_MEM -> 0x6000_0000 uncached DDR2
                end else if (d_va[29:24] == 6'h30) begin
                    d_direct_pa = {8'h10, d_va[23:0]};     // 0xB0xx -> 0x10xx MMIO
                end else if (d_va[29:24] == 6'h32) begin
                    d_direct_pa = {8'h20, d_va[23:0]};     // 0xB2xx -> 0x20xx ULPI USB
                end else if (d_va[29:24] == 6'h33) begin
                    d_direct_pa = {8'h30, d_va[23:0]};     // 0xB3xx -> 0x30xx Scratchpad SRAM
                end else if (d_va[29:24] == 6'h3F) begin
                    d_direct_pa = {8'h00, d_va[23:0]};     // 0xBFxx -> 0x00xx Boot ROM
                end else begin
                    d_direct_fault  = 1'b1;
                    d_direct_reason = REASON_SEG;
                end
            end
        end
    end

    assign d_stall  = d_req && !d_res_vld;
    assign d_pa     = d_res_pa;
    assign d_fault  = d_res_vld && d_res_fault;
    assign d_reason = d_res_reason;

    // -------------------------------------------------------------------------
    // Shared 2-Stage 32-Entry CAM Engine & Single-Read-Port LUTRAM Lookup
    // -------------------------------------------------------------------------
    wire [NUM_ENTRIES-1:0] cam_match_vec;
    genvar gk;
    generate
        for (gk = 0; gk < NUM_ENTRIES; gk = gk + 1) begin: gen_cam
            assign cam_match_vec[gk] =
                tlb_present[gk] &&
                (tlb_vpn[gk] == eng_vpn_q) &&
                (tlb_g[gk] || (tlb_asid[gk] == eng_asid_q));
        end
    endgenerate

    reg             eng_hit_any;
    reg [IDX_W-1:0] eng_hit_idx;
    integer pk;
    always @(*) begin
        eng_hit_any = 1'b0;
        eng_hit_idx = {IDX_W{1'b0}};
        for (pk = 0; pk < NUM_ENTRIES; pk = pk + 1) begin
            if (match_vec_q[pk]) begin
                eng_hit_any = 1'b1;
                eng_hit_idx = pk[IDX_W-1:0];
            end
        end
    end

    wire [27:0] eng_lo_rdata = tlb_lo_ram[eng_hit_idx];
    wire [19:0] eng_lo_ppn   = eng_lo_rdata[27:8];
    wire [7:0]  eng_lo_flags = eng_lo_rdata[7:0];

    wire [27:0] csr_lo_rdata = tlb_lo_ram[tlb_index];
    wire [19:0] csr_lo_ppn   = csr_lo_rdata[27:8];
    wire [7:0]  csr_lo_flags = csr_lo_rdata[7:0];

    wire             lo_we    = rst_n && csr_wen && (csr_addr == CSR_MTLB_CMD) &&
                                ((csr_wdata[2:0] == CMD_TLBWI) || (csr_wdata[2:0] == CMD_TLBWR));
    wire [IDX_W-1:0] lo_waddr = (csr_wdata[2:0] == CMD_TLBWI) ? tlb_index : tlb_random;
    always @(posedge clk) begin
        if (lo_we) begin
            tlb_vpn[lo_waddr]    <= entryhi_vpn;
            tlb_asid[lo_waddr]   <= entryhi_asid;
            tlb_lo_ram[lo_waddr] <= {entrylo_ppn, entrylo_flags};
        end
    end

    // Synchronous D-port permission check from LUTRAM output (Cycle 2: ENG_READ)
    reg [19:0] d_eval_ppn;
    reg        d_eval_fault;
    reg [3:0]  d_eval_reason;
    always @(*) begin
        d_eval_ppn    = 20'd0;
        d_eval_fault  = 1'b0;
        d_eval_reason = REASON_NONE;
        if (!eng_hit_any) begin
            d_eval_fault  = 1'b1;
            d_eval_reason = REASON_MISS;
        end else if (!eng_lo_flags[BIT_V]) begin
            d_eval_fault  = 1'b1;
            d_eval_reason = REASON_INVALID;
        end else if (!eng_m_q && !eng_lo_flags[BIT_U]) begin
            d_eval_fault  = 1'b1;
            d_eval_reason = REASON_PERM;
        end else if (!eng_w_q && !eng_lo_flags[BIT_R]) begin
            d_eval_fault  = 1'b1;
            d_eval_reason = REASON_PERM;
        end else if (eng_w_q && !eng_lo_flags[BIT_W]) begin
            d_eval_fault  = 1'b1;
            d_eval_reason = REASON_PERM;
        end else if (eng_w_q && !eng_lo_flags[BIT_D]) begin
            d_eval_fault  = 1'b1;
            d_eval_reason = REASON_MOD;
        end else begin
            if (!eng_lo_flags[BIT_C] && (eng_lo_ppn[19:16] == 4'h4))
                d_eval_ppn = {4'h6, eng_lo_ppn[15:0]};
            else
                d_eval_ppn = eng_lo_ppn;
        end
    end

    // 4-entry micro-DTLB lookup for 1-cycle user data hits
    wire [3:0] utlb_d_match = {
        utlb_d_vld[3] && (utlb_d_vpn[3] == d_va[31:12]) && (utlb_d_flags[3][BIT_G] || (utlb_d_asid[3] == entryhi_asid)),
        utlb_d_vld[2] && (utlb_d_vpn[2] == d_va[31:12]) && (utlb_d_flags[2][BIT_G] || (utlb_d_asid[2] == entryhi_asid)),
        utlb_d_vld[1] && (utlb_d_vpn[1] == d_va[31:12]) && (utlb_d_flags[1][BIT_G] || (utlb_d_asid[1] == entryhi_asid)),
        utlb_d_vld[0] && (utlb_d_vpn[0] == d_va[31:12]) && (utlb_d_flags[0][BIT_G] || (utlb_d_asid[0] == entryhi_asid))
    };
    wire utlb_d_hit = |utlb_d_match;
    reg [19:0] utlb_d_sel_ppn;
    reg [7:0]  utlb_d_sel_flags;
    always @(*) begin
        utlb_d_sel_ppn   = utlb_d_ppn[0];
        utlb_d_sel_flags = utlb_d_flags[0];
        if (utlb_d_match[1]) begin
            utlb_d_sel_ppn   = utlb_d_ppn[1];
            utlb_d_sel_flags = utlb_d_flags[1];
        end else if (utlb_d_match[2]) begin
            utlb_d_sel_ppn   = utlb_d_ppn[2];
            utlb_d_sel_flags = utlb_d_flags[2];
        end else if (utlb_d_match[3]) begin
            utlb_d_sel_ppn   = utlb_d_ppn[3];
            utlb_d_sel_flags = utlb_d_flags[3];
        end
    end

    reg [19:0] utlb_d_eval_ppn;
    reg        utlb_d_eval_fault;
    reg [3:0]  utlb_d_eval_reason;
    always @(*) begin
        utlb_d_eval_ppn    = 20'd0;
        utlb_d_eval_fault  = 1'b0;
        utlb_d_eval_reason = REASON_NONE;
        if (!utlb_d_sel_flags[BIT_V]) begin
            utlb_d_eval_fault  = 1'b1;
            utlb_d_eval_reason = REASON_INVALID;
        end else if (!d_m_mode && !utlb_d_sel_flags[BIT_U]) begin
            utlb_d_eval_fault  = 1'b1;
            utlb_d_eval_reason = REASON_PERM;
        end else if (!d_write && !utlb_d_sel_flags[BIT_R]) begin
            utlb_d_eval_fault  = 1'b1;
            utlb_d_eval_reason = REASON_PERM;
        end else if (d_write && !utlb_d_sel_flags[BIT_W]) begin
            utlb_d_eval_fault  = 1'b1;
            utlb_d_eval_reason = REASON_PERM;
        end else if (d_write && !utlb_d_sel_flags[BIT_D]) begin
            utlb_d_eval_fault  = 1'b1;
            utlb_d_eval_reason = REASON_MOD;
        end else begin
            if (!utlb_d_sel_flags[BIT_C] && (utlb_d_sel_ppn[19:16] == 4'h4))
                utlb_d_eval_ppn = {4'h6, utlb_d_sel_ppn[15:0]};
            else
                utlb_d_eval_ppn = utlb_d_sel_ppn;
        end
    end

    wire need_d_lookup = d_req && !d_direct && !utlb_d_hit && !d_res_vld && !d_abort;
    wire need_i_lookup = i_req && !i_direct && !utlb_i_hit && !utlb_i_sec_hit && !i_miss_match;

    // -------------------------------------------------------------------------
    // Synchronous state machine, CSR updates, LUTRAM writes, and fault capture
    // -------------------------------------------------------------------------
    integer sk;
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            tlb_index      <= {IDX_W{1'b0}};
            tlb_probe_miss <= 1'b0;
            tlb_random     <= NUM_ENTRIES - 1;
            tlb_wired      <= {IDX_W{1'b0}};
            entryhi_vpn    <= 20'd0;
            entryhi_asid   <= 8'd0;
            entrylo_ppn    <= 20'd0;
            entrylo_flags  <= 8'd0;
            tlb_en         <= 1'b0;
            tlb_status     <= 7'd0;
            tlb_present    <= {NUM_ENTRIES{1'b0}};
            tlb_g          <= {NUM_ENTRIES{1'b0}};
            utlb_i_vld     <= 4'd0;
            utlb_d_vld     <= 4'd0;
            utlb_d_repl    <= 2'd0;
            for (sk = 0; sk < 4; sk = sk + 1) begin
                utlb_i_vpn[sk]   <= 20'd0;
                utlb_i_asid[sk]  <= 8'd0;
                utlb_i_ppn[sk]   <= 20'd0;
                utlb_i_flags[sk] <= 8'd0;
                utlb_d_vpn[sk]   <= 20'd0;
                utlb_d_asid[sk]  <= 8'd0;
                utlb_d_ppn[sk]   <= 20'd0;
                utlb_d_flags[sk] <= 8'd0;
            end
            i_miss_hold    <= 1'b0;
            i_miss_vpn     <= 20'd0;
            d_res_vld      <= 1'b0;
            d_res_pa       <= 32'd0;
            d_res_fault    <= 1'b0;
            d_res_reason   <= REASON_NONE;
            eng_state      <= ENG_IDLE;
            eng_req_q      <= REQ_NONE;
            eng_vpn_q      <= 20'd0;
            eng_va_lo_q    <= 12'd0;
            eng_asid_q     <= 8'd0;
            eng_m_q        <= 1'b0;
            eng_w_q        <= 1'b0;
            match_vec_q    <= {NUM_ENTRIES{1'b0}};
            tlb_busy_r     <= 1'b0;
        end else begin
            // Free-running random replacement index clamped to [tlb_wired .. 31]
            if (tlb_random <= tlb_wired)
                tlb_random <= NUM_ENTRIES - 1;
            else
                tlb_random <= tlb_random - {{(IDX_W-1){1'b0}}, 1'b1};

            if (fault_commit) begin
                entryhi_vpn <= fault_va[31:12];
                tlb_status  <= {fault_was_user, fault_is_exec, fault_is_write, fault_reason};
            end

            // Acknowledge I-miss fault once AHB/frontend consumes it
            if (i_miss_ack)
                i_miss_hold <= 1'b0;

            // Consume, abort, or 1-cycle latch direct / micro-DTLB translation
            if (d_consume || d_abort || tlb_inval_now) begin
                d_res_vld <= 1'b0;
            end else if (d_req && !d_res_vld && d_direct) begin
                d_res_vld    <= 1'b1;
                d_res_pa     <= d_direct_pa;
                d_res_fault  <= d_direct_fault;
                d_res_reason <= d_direct_reason;
            end else if (d_req && !d_res_vld && utlb_d_hit) begin
                d_res_vld    <= 1'b1;
                d_res_pa     <= {utlb_d_eval_ppn, d_va[11:0]};
                d_res_fault  <= utlb_d_eval_fault;
                d_res_reason <= utlb_d_eval_reason;
            end

            // Invalidate micro-ITLB, micro-DTLB and I-miss cache on TLB/CTRL/ASID updates
            if (tlb_inval_now) begin
                utlb_i_vld  <= 4'd0;
                utlb_d_vld  <= 4'd0;
                i_miss_hold <= 1'b0;
            end else if (utlb_i_promote && !((eng_state == ENG_READ) && (eng_req_q == REQ_I) && eng_hit_any)) begin
                // 1-cycle swap of matching secondary slot into MRU slot 0
                utlb_i_vld[0] <= 1'b1;
                if (utlb_i_sec_match[1]) begin
                    utlb_i_vld[1]   <= utlb_i_vld[0];
                    utlb_i_vpn[0]   <= utlb_i_vpn[1];   utlb_i_vpn[1]   <= utlb_i_vpn[0];
                    utlb_i_asid[0]  <= utlb_i_asid[1];  utlb_i_asid[1]  <= utlb_i_asid[0];
                    utlb_i_ppn[0]   <= utlb_i_ppn[1];   utlb_i_ppn[1]   <= utlb_i_ppn[0];
                    utlb_i_flags[0] <= utlb_i_flags[1]; utlb_i_flags[1] <= utlb_i_flags[0];
                end else if (utlb_i_sec_match[2]) begin
                    utlb_i_vld[2]   <= utlb_i_vld[0];
                    utlb_i_vpn[0]   <= utlb_i_vpn[2];   utlb_i_vpn[2]   <= utlb_i_vpn[0];
                    utlb_i_asid[0]  <= utlb_i_asid[2];  utlb_i_asid[2]  <= utlb_i_asid[0];
                    utlb_i_ppn[0]   <= utlb_i_ppn[2];   utlb_i_ppn[2]   <= utlb_i_ppn[0];
                    utlb_i_flags[0] <= utlb_i_flags[2]; utlb_i_flags[2] <= utlb_i_flags[0];
                end else begin
                    utlb_i_vld[3]   <= utlb_i_vld[0];
                    utlb_i_vpn[0]   <= utlb_i_vpn[3];   utlb_i_vpn[3]   <= utlb_i_vpn[0];
                    utlb_i_asid[0]  <= utlb_i_asid[3];  utlb_i_asid[3]  <= utlb_i_asid[0];
                    utlb_i_ppn[0]   <= utlb_i_ppn[3];   utlb_i_ppn[3]   <= utlb_i_ppn[0];
                    utlb_i_flags[0] <= utlb_i_flags[3]; utlb_i_flags[3] <= utlb_i_flags[0];
                end
            end

            // Shared 2-cycle CAM engine (TLBP has highest priority and preempts speculative I-lookups)
            if (cmd_tlbp_now) begin
                eng_state  <= ENG_CMP;
                eng_req_q  <= REQ_PROBE;
                eng_vpn_q  <= entryhi_vpn;
                eng_asid_q <= entryhi_asid;
                tlb_busy_r <= 1'b1;
            end else case (eng_state)
                ENG_IDLE: begin
                    tlb_busy_r <= 1'b0;
                    if (!tlb_inval_now && !cmd_tlbr_now) begin
                        if (need_d_lookup) begin
                            eng_state   <= ENG_CMP;
                            eng_req_q   <= REQ_D;
                            eng_vpn_q   <= d_va[31:12];
                            eng_va_lo_q <= d_va[11:0];
                            eng_asid_q  <= entryhi_asid;
                            eng_m_q     <= d_m_mode;
                            eng_w_q     <= d_write;
                        end else if (need_i_lookup) begin
                            eng_state  <= ENG_CMP;
                            eng_req_q  <= REQ_I;
                            eng_vpn_q  <= i_va[31:12];
                            eng_asid_q <= entryhi_asid;
                        end
                    end
                end

                ENG_CMP: begin
                    if ((eng_req_q == REQ_D) && (!d_req || d_abort)) begin
                        eng_state <= ENG_IDLE;
                        eng_req_q <= REQ_NONE;
                    end else if ((eng_req_q == REQ_I) && (!i_req || tlb_inval_now)) begin
                        eng_state <= ENG_IDLE;
                        eng_req_q <= REQ_NONE;
                    end else begin
                        match_vec_q <= cam_match_vec;
                        eng_state   <= ENG_READ;
                    end
                end

                ENG_READ: begin
                    eng_state  <= ENG_IDLE;
                    eng_req_q  <= REQ_NONE;
                    tlb_busy_r <= 1'b0;

                    if (eng_req_q == REQ_PROBE) begin
                        if (eng_hit_any) begin
                            tlb_probe_miss <= 1'b0;
                            tlb_index      <= eng_hit_idx;
                        end else begin
                            tlb_probe_miss <= 1'b1;
                        end
                    end else if (eng_req_q == REQ_D) begin
                        if (!tlb_inval_now && eng_hit_any) begin
                            utlb_d_vld[utlb_d_repl]   <= 1'b1;
                            utlb_d_vpn[utlb_d_repl]   <= eng_vpn_q;
                            utlb_d_asid[utlb_d_repl]  <= eng_asid_q;
                            utlb_d_ppn[utlb_d_repl]   <= eng_lo_ppn;
                            utlb_d_flags[utlb_d_repl] <= eng_lo_flags;
                            utlb_d_repl               <= utlb_d_repl + 2'd1;
                        end
                        if (d_req && !d_abort) begin
                            d_res_vld    <= 1'b1;
                            d_res_pa     <= {d_eval_ppn, eng_va_lo_q};
                            d_res_fault  <= d_eval_fault;
                            d_res_reason <= d_eval_reason;
                        end
                    end else if (eng_req_q == REQ_I) begin
                        if (!tlb_inval_now) begin
                            if (eng_hit_any) begin
                                utlb_i_vld[3]   <= utlb_i_vld[2];
                                utlb_i_vpn[3]   <= utlb_i_vpn[2];
                                utlb_i_asid[3]  <= utlb_i_asid[2];
                                utlb_i_ppn[3]   <= utlb_i_ppn[2];
                                utlb_i_flags[3] <= utlb_i_flags[2];
                                utlb_i_vld[2]   <= utlb_i_vld[1];
                                utlb_i_vpn[2]   <= utlb_i_vpn[1];
                                utlb_i_asid[2]  <= utlb_i_asid[1];
                                utlb_i_ppn[2]   <= utlb_i_ppn[1];
                                utlb_i_flags[2] <= utlb_i_flags[1];
                                utlb_i_vld[1]   <= utlb_i_vld[0];
                                utlb_i_vpn[1]   <= utlb_i_vpn[0];
                                utlb_i_asid[1]  <= utlb_i_asid[0];
                                utlb_i_ppn[1]   <= utlb_i_ppn[0];
                                utlb_i_flags[1] <= utlb_i_flags[0];
                                utlb_i_vld[0]   <= 1'b1;
                                utlb_i_vpn[0]   <= eng_vpn_q;
                                utlb_i_asid[0]  <= eng_asid_q;
                                utlb_i_ppn[0]   <= eng_lo_ppn;
                                utlb_i_flags[0] <= eng_lo_flags;
                            end else if (i_req && (i_va[31:12] == eng_vpn_q)) begin
                                i_miss_hold <= 1'b1;
                                i_miss_vpn  <= eng_vpn_q;
                            end
                        end
                    end
                end

                default: begin
                    eng_state  <= ENG_IDLE;
                    eng_req_q  <= REQ_NONE;
                    tlb_busy_r <= 1'b0;
                end
            endcase

            // CSR writes & TLB management commands
            if (csr_wen) begin
                case (csr_addr)
                    CSR_MTLB_INDEX: begin
                        tlb_index      <= csr_wdata[IDX_W-1:0];
                        tlb_probe_miss <= csr_wdata[31];
                    end
                    CSR_MTLB_WIRED: begin
                        tlb_wired <= csr_wdata[IDX_W-1:0];
                        if (tlb_random < csr_wdata[IDX_W-1:0])
                            tlb_random <= NUM_ENTRIES - 1;
                    end
                    CSR_MTLB_ENTRYHI: begin
                        entryhi_vpn  <= csr_wdata[31:12];
                        entryhi_asid <= csr_wdata[7:0];
                    end
                    CSR_MTLB_ENTRYLO: begin
                        entrylo_ppn   <= csr_wdata[31:12];
                        entrylo_flags <= csr_wdata[7:0];
                    end
                    CSR_MTLB_CTRL: begin
                        tlb_en <= csr_wdata[0];
                    end
                    CSR_MTLB_CMD: begin
                        case (csr_wdata[2:0])
                            CMD_TLBR: begin
                                entryhi_vpn   <= tlb_vpn[tlb_index];
                                entryhi_asid  <= tlb_asid[tlb_index];
                                entrylo_ppn   <= csr_lo_ppn;
                                entrylo_flags <= tlb_present[tlb_index] ? csr_lo_flags : (csr_lo_flags & 8'hFE);
                            end
                            CMD_TLBWI: begin
                                tlb_present[tlb_index] <= 1'b1;
                                tlb_g[tlb_index]       <= entrylo_flags[BIT_G];
                            end
                            CMD_TLBWR: begin
                                tlb_present[tlb_random] <= 1'b1;
                                tlb_g[tlb_random]       <= entrylo_flags[BIT_G];
                            end
                            CMD_FLUSH_ALL: begin
                                tlb_present <= {NUM_ENTRIES{1'b0}};
                            end
                            CMD_FLUSH_ASID: begin
                                for (sk = 0; sk < NUM_ENTRIES; sk = sk + 1) begin
                                    if (!tlb_g[sk] && (tlb_asid[sk] == entryhi_asid))
                                        tlb_present[sk] <= 1'b0;
                                end
                            end
                            CMD_FLUSH_NONGB: begin
                                for (sk = 0; sk < NUM_ENTRIES; sk = sk + 1) begin
                                    if (!tlb_g[sk])
                                        tlb_present[sk] <= 1'b0;
                                end
                            end
                            default: ; // CMD_TLBP handled by shared engine
                        endcase
                    end
                    default: ;
                endcase
            end
        end
    end

endmodule

`ifndef YOSYS
`default_nettype wire
`endif
