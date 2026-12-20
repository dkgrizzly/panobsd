// SPDX-License-Identifier: GPL-3.0-or-later
// Icarus Verilog Unit Testbench for pipelined LUTRAM hazard3_mmu_tlb (SPEC-001)

`timescale 1ns / 1ps

module tb_mmu_tlb;

    localparam [11:0]
        CSR_MTLB_INDEX   = 12'h7c0,
        CSR_MTLB_RANDOM  = 12'h7c1,
        CSR_MTLB_WIRED   = 12'h7c2,
        CSR_MTLB_ENTRYHI = 12'h7c3,
        CSR_MTLB_ENTRYLO = 12'h7c4,
        CSR_MTLB_CMD     = 12'h7c5,
        CSR_MTLB_CTRL    = 12'h7c6,
        CSR_MTLB_STATUS  = 12'h7c7;

    localparam [31:0]
        CMD_TLBR        = 32'd0,
        CMD_TLBWI       = 32'd1,
        CMD_TLBWR       = 32'd2,
        CMD_TLBP        = 32'd3,
        CMD_FLUSH_ALL   = 32'd4,
        CMD_FLUSH_ASID  = 32'd5,
        CMD_FLUSH_NONGB = 32'd6;

    // Flags [7]=C, [6]=U, [5]=X, [4]=W, [3]=R, [2]=G, [1]=D, [0]=V
    localparam [31:0]
        FL_V = 32'h01,
        FL_D = 32'h02,
        FL_G = 32'h04,
        FL_R = 32'h08,
        FL_W = 32'h10,
        FL_X = 32'h20,
        FL_U = 32'h40,
        FL_C = 32'h80;

    localparam [3:0]
        REASON_NONE    = 4'd0,
        REASON_MISS    = 4'd1,
        REASON_INVALID = 4'd2,
        REASON_MOD     = 4'd3,
        REASON_PERM    = 4'd4,
        REASON_SEG     = 4'd5;

    reg         clk = 1'b0;
    always #10 clk = ~clk;

    reg         rst_n = 1'b0;
    reg  [11:0] csr_addr = 12'd0;
    reg         csr_wen  = 1'b0;
    reg  [31:0] csr_wdata = 32'd0;
    wire [31:0] csr_rdata;

    reg         fault_commit = 1'b0;
    reg  [31:0] fault_va = 32'd0;
    reg  [3:0]  fault_reason = 4'd0;
    reg         fault_is_write = 1'b0;
    reg         fault_is_exec = 1'b0;
    reg         fault_was_user = 1'b0;

    reg  [31:0] i_va = 32'd0;
    reg         i_m_mode = 1'b1;
    reg         i_req = 1'b0;
    reg         i_miss_ack = 1'b0;
    wire [31:0] i_pa;
    wire        i_fault;
    wire [3:0]  i_reason;
    wire        i_stall;

    reg  [31:0] d_va = 32'd0;
    reg         d_m_mode = 1'b1;
    reg         d_write = 1'b0;
    reg         d_req = 1'b0;
    reg         d_consume = 1'b0;
    reg         d_abort = 1'b0;
    wire [31:0] d_pa;
    wire        d_fault;
    wire [3:0]  d_reason;
    wire        d_stall;
    wire        tlb_busy;

    hazard3_mmu_tlb #(.NUM_ENTRIES(64), .IDX_W(6)) dut (
        .clk            (clk),
        .rst_n          (rst_n),
        .csr_addr       (csr_addr),
        .csr_wen        (csr_wen),
        .csr_wdata      (csr_wdata),
        .csr_rdata      (csr_rdata),
        .fault_commit   (fault_commit),
        .fault_va       (fault_va),
        .fault_reason   (fault_reason),
        .fault_is_write (fault_is_write),
        .fault_is_exec  (fault_is_exec),
        .fault_was_user (fault_was_user),
        .i_va           (i_va),
        .i_m_mode       (i_m_mode),
        .i_req          (i_req),
        .i_miss_ack     (i_miss_ack),
        .i_pa           (i_pa),
        .i_fault        (i_fault),
        .i_reason       (i_reason),
        .i_stall        (i_stall),
        .d_va           (d_va),
        .d_m_mode       (d_m_mode),
        .d_write        (d_write),
        .d_req          (d_req),
        .d_consume      (d_consume),
        .d_abort        (d_abort),
        .d_pa           (d_pa),
        .d_fault        (d_fault),
        .d_reason       (d_reason),
        .d_stall        (d_stall),
        .tlb_busy       (tlb_busy)
    );

    task csr_write(input [11:0] addr, input [31:0] data);
        begin
            @(negedge clk);
            csr_addr  <= addr;
            csr_wdata <= data;
            csr_wen   <= 1'b1;
            @(posedge clk);
            #1;
            csr_wen   <= 1'b0;
            while (tlb_busy) begin
                @(posedge clk);
                #1;
            end
        end
    endtask

    task csr_read(input [11:0] addr, output [31:0] data);
        begin
            csr_addr <= addr;
            #1;
            data = csr_rdata;
        end
    endtask

    task check_d(
        input [31:0]  va,
        input         m_mode,
        input         wr,
        input         exp_fast,
        input         exp_fault,
        input [31:0]  exp_pa,
        input [3:0]   exp_reason,
        input [127:0] tag
    );
        integer cyc;
        begin
            @(negedge clk);
            d_va      <= va;
            d_m_mode  <= m_mode;
            d_write   <= wr;
            d_req     <= 1'b1;
            d_consume <= 1'b0;
            d_abort   <= 1'b0;
            #1;
            cyc = 0;
            while (d_stall) begin
                @(posedge clk);
                #1;
                cyc = cyc + 1;
                if (cyc > 8) begin
                    $display("FAIL D[%s]: timeout waiting for !d_stall", tag);
                    $fatal(1);
                end
            end
            if (exp_fast && cyc !== 1) begin
                $display("FAIL D[%s]: expected 1-cycle registered direct lookup, got cyc=%0d", tag, cyc);
                $fatal(1);
            end
            if (!exp_fast && cyc > 4) begin
                $display("FAIL D[%s]: CAM lookup took too many cycles: %0d", tag, cyc);
                $fatal(1);
            end
            if (d_fault !== exp_fault || d_reason !== exp_reason || (!exp_fault && d_pa !== exp_pa)) begin
                $display("FAIL D[%s]: va=%08x m=%b w=%b -> fault=%b (exp %b) reason=%0d (exp %0d) pa=%08x (exp %08x)",
                         tag, va, m_mode, wr, d_fault, exp_fault, d_reason, exp_reason, d_pa, exp_pa);
                $fatal(1);
            end
            // Consume translation result
            @(negedge clk);
            d_consume <= 1'b1;
            @(posedge clk);
            #1;
            d_req     <= 1'b0;
            d_consume <= 1'b0;
        end
    endtask

    task check_i(
        input [31:0]  va,
        input         m_mode,
        input         exp_zero_cycle,
        input         exp_fault,
        input [31:0]  exp_pa,
        input [3:0]   exp_reason,
        input [127:0] tag
    );
        integer cyc;
        begin
            @(negedge clk);
            i_va       <= va;
            i_m_mode   <= m_mode;
            i_req      <= 1'b1;
            i_miss_ack <= 1'b0;
            #1;
            if (exp_zero_cycle && i_stall !== 1'b0) begin
                $display("FAIL I[%s]: expected 0-cycle lookup, i_stall=1", tag);
                $fatal(1);
            end
            cyc = 0;
            while (i_stall) begin
                @(posedge clk);
                #1;
                cyc = cyc + 1;
                if (cyc > 8) begin
                    $display("FAIL I[%s]: timeout waiting for !i_stall", tag);
                    $fatal(1);
                end
            end
            if (i_fault !== exp_fault || i_reason !== exp_reason || (!exp_fault && i_pa !== exp_pa)) begin
                $display("FAIL I[%s]: va=%08x m=%b -> fault=%b (exp %b) reason=%0d (exp %0d) pa=%08x (exp %08x)",
                         tag, va, m_mode, i_fault, exp_fault, i_reason, exp_reason, i_pa, exp_pa);
                $fatal(1);
            end
            if (i_fault && i_reason == REASON_MISS) begin
                @(negedge clk);
                i_miss_ack <= 1'b1;
                @(posedge clk);
                #1;
                i_miss_ack <= 1'b0;
            end else begin
                @(posedge clk);
                #1;
            end
            i_req <= 1'b0;
        end
    endtask

    reg [31:0] r0, r1;
    integer k;

    initial begin
        rst_n = 1'b0;
        repeat (4) @(posedge clk);
        rst_n = 1'b1;
        #1;

        // 1. Reset state: MMU disabled -> 0-cycle 1:1 bypass
        csr_read(CSR_MTLB_CTRL, r0);
        if (r0 !== 32'd0) begin $display("FAIL: MTLB_CTRL reset=%08x", r0); $fatal(1); end
        check_i(32'h0000_0104, 1'b0, 1'b1, 1'b0, 32'h0000_0104, REASON_NONE, "rst_i");
        check_d(32'h8001_2340, 1'b0, 1'b1, 1'b1, 1'b0, 32'h8001_2340, REASON_NONE, "rst_d");

        // 2. MTLB_RANDOM wraps at MTLB_WIRED (6..63)
        csr_write(CSR_MTLB_WIRED, 32'd6);
        for (k = 0; k < 80; k = k + 1) begin
            @(posedge clk);
            #1;
            csr_read(CSR_MTLB_RANDOM, r0);
            if (r0 < 32'd6 || r0 >= 32'd64) begin
                $display("FAIL: MTLB_RANDOM=%0d out of [6..63]", r0); $fatal(1);
            end
        end

        // 3. TLBWI, TLBR, TLBP, and enable MMU
        csr_write(CSR_MTLB_INDEX,   32'd2);
        csr_write(CSR_MTLB_ENTRYHI, 32'h0001_0003); // VPN=0x00010, ASID=3
        csr_write(CSR_MTLB_ENTRYLO, 32'h4020_0000 | FL_C | FL_U | FL_R | FL_W | FL_X | FL_D | FL_V);
        csr_write(CSR_MTLB_CMD,     CMD_TLBWI);

        // Clear working regs then TLBR from index 2
        csr_write(CSR_MTLB_ENTRYHI, 32'd0);
        csr_write(CSR_MTLB_ENTRYLO, 32'd0);
        csr_write(CSR_MTLB_INDEX,   32'd2);
        csr_write(CSR_MTLB_CMD,     CMD_TLBR);
        csr_read(CSR_MTLB_ENTRYHI, r0);
        csr_read(CSR_MTLB_ENTRYLO, r1);
        if (r0 !== 32'h0001_0003 || r1 !== (32'h4020_0000 | FL_C | FL_U | FL_R | FL_W | FL_X | FL_D | FL_V)) begin
            $display("FAIL: TLBR hi=%08x lo=%08x", r0, r1); $fatal(1);
        end

        // Probe hit & miss (via shared CAM engine -> csr_write waits for !tlb_busy)
        csr_write(CSR_MTLB_INDEX,   32'd0);
        csr_write(CSR_MTLB_CMD,     CMD_TLBP);
        csr_read(CSR_MTLB_INDEX, r0);
        if (r0 !== 32'h0000_0002) begin $display("FAIL: TLBP hit idx=%08x", r0); $fatal(1); end

        csr_write(CSR_MTLB_ENTRYHI, 32'h0001_0004); // wrong ASID
        csr_write(CSR_MTLB_CMD,     CMD_TLBP);
        csr_read(CSR_MTLB_INDEX, r0);
        if (r0[31] !== 1'b1) begin $display("FAIL: TLBP ASID miss=%08x", r0); $fatal(1); end

        // Restore ASID=3 and enable MMU
        csr_write(CSR_MTLB_ENTRYHI, 32'h0001_0003);
        csr_write(CSR_MTLB_CTRL,    32'd1);

        // 4. 0-cycle KSEG0, KSEG1_MEM (I->0x4xxx, D->0x6xxx), KSEG1_IO, unmapped KSEG1
        check_i(32'h8001_2040, 1'b1, 1'b1, 1'b0, 32'h4001_2040, REASON_NONE, "kseg0_i");
        check_d(32'h8001_2040, 1'b1, 1'b1, 1'b1, 1'b0, 32'h4001_2040, REASON_NONE, "kseg0_d");
        check_i(32'hA001_2040, 1'b1, 1'b1, 1'b0, 32'h4001_2040, REASON_NONE, "kseg1_i");
        check_d(32'hA001_2040, 1'b1, 1'b1, 1'b1, 1'b0, 32'h6001_2040, REASON_NONE, "kseg1_d");
        check_d(32'hB000_1010, 1'b1, 1'b1, 1'b1, 1'b0, 32'h1000_1010, REASON_NONE, "kseg1_mmio");
        check_d(32'hB200_0004, 1'b1, 1'b0, 1'b1, 1'b0, 32'h2000_0004, REASON_NONE, "kseg1_usb");
        check_d(32'hB300_0100, 1'b1, 1'b1, 1'b1, 1'b0, 32'h3000_0100, REASON_NONE, "kseg1_spad");
        check_i(32'hBF00_0080, 1'b1, 1'b1, 1'b0, 32'h0000_0080, REASON_NONE, "kseg1_romi");
        check_d(32'hBF00_0080, 1'b1, 1'b0, 1'b1, 1'b0, 32'h0000_0080, REASON_NONE, "kseg1_romd");
        check_d(32'hB800_0000, 1'b1, 1'b0, 1'b1, 1'b1, 32'd0,        REASON_SEG,  "kseg1_bad");

        // 0-cycle U-mode segment fault on >= 0x8000_0000
        check_i(32'h8000_0000, 1'b0, 1'b1, 1'b1, 32'd0, REASON_SEG, "u_seg_i");
        check_d(32'hA000_0000, 1'b0, 1'b0, 1'b1, 1'b1, 32'd0, REASON_SEG, "u_seg_d");

        // 5. USEG entry translation: first I-fetch fills utlb_i, second fetch in same page is 0-cycle!
        check_i(32'h0001_0ABC, 1'b0, 1'b0, 1'b0, 32'h4020_0ABC, REASON_NONE, "u_fill_i");
        check_i(32'h0001_0AC0, 1'b0, 1'b1, 1'b0, 32'h4020_0AC0, REASON_NONE, "u_hit_i0");
        check_d(32'h0001_0ABC, 1'b0, 1'b1, 1'b0, 1'b0, 32'h4020_0ABC, REASON_NONE, "u_hit_dw");
        csr_write(CSR_MTLB_ENTRYHI, 32'h0000_0004); // switch ASID=4
        check_i(32'h0001_0ABC, 1'b0, 1'b0, 1'b1, 32'd0, REASON_MISS, "u_asid_miss");

        // 6. KSEG2 mapped + C=0 uncached alias on D-port only + Global G=1
        csr_write(CSR_MTLB_INDEX,   32'd0);
        csr_write(CSR_MTLB_ENTRYHI, 32'hC000_2004);
        csr_write(CSR_MTLB_ENTRYLO, 32'h4030_0000 | FL_G | FL_R | FL_W | FL_X | FL_D | FL_V); // C=0!
        csr_write(CSR_MTLB_CMD,     CMD_TLBWI);
        check_i(32'hC000_2120, 1'b1, 1'b0, 1'b0, 32'h4030_0120, REASON_NONE, "k2_c0_i");
        check_d(32'hC000_2120, 1'b1, 1'b1, 1'b0, 1'b0, 32'h6030_0120, REASON_NONE, "k2_c0_d");
        check_d(32'hC000_2120, 1'b0, 1'b0, 1'b1, 1'b1, 32'd0,        REASON_SEG,  "k2_u_seg");

        // 7. V=0, D=0, R/W/X/U permission checks
        csr_write(CSR_MTLB_INDEX,   32'd1);
        csr_write(CSR_MTLB_ENTRYHI, 32'h0002_0004);
        csr_write(CSR_MTLB_ENTRYLO, 32'h4040_0000 | FL_C | FL_U | FL_R | FL_W); // V=0
        csr_write(CSR_MTLB_CMD,     CMD_TLBWI);
        check_d(32'h0002_0004, 1'b0, 1'b0, 1'b0, 1'b1, 32'd0, REASON_INVALID, "d_inv");

        // Set V=1, R=1, W=1, D=0, U=0 (supervisor-only page!)
        csr_write(CSR_MTLB_ENTRYLO, 32'h4040_0000 | FL_C | FL_R | FL_W | FL_V);
        csr_write(CSR_MTLB_CMD,     CMD_TLBWI);
        check_d(32'h0002_0004, 1'b0, 1'b0, 1'b0, 1'b1, 32'd0,        REASON_PERM, "d_u_perm");
        check_d(32'h0002_0004, 1'b1, 1'b0, 1'b0, 1'b0, 32'h4040_0004, REASON_NONE, "d_m_ok");
        check_d(32'h0002_0004, 1'b1, 1'b1, 1'b0, 1'b1, 32'd0,        REASON_MOD,  "d_mod");
        check_i(32'h0002_0004, 1'b1, 1'b0, 1'b1, 32'd0,        REASON_PERM, "i_nox");

        // 8. fault_commit captures VPN + MTLB_STATUS without clobbering ASID
        @(negedge clk);
        fault_commit   <= 1'b1;
        fault_va       <= 32'h1234_5678;
        fault_reason   <= REASON_MOD;
        fault_is_write <= 1'b1;
        fault_is_exec  <= 1'b0;
        fault_was_user <= 1'b1;
        @(posedge clk);
        #1;
        fault_commit <= 1'b0;
        csr_read(CSR_MTLB_ENTRYHI, r0);
        csr_read(CSR_MTLB_STATUS,  r1);
        if (r0 !== 32'h1234_5004 || r1 !== 32'h0000_0053) begin
            $display("FAIL: fault_commit hi=%08x status=%08x", r0, r1); $fatal(1);
        end

        // 9. FLUSH_ASID preserves G=1, drops non-G matching ASID, keeps other ASIDs
        csr_write(CSR_MTLB_ENTRYHI, 32'h0000_0003); // flush ASID=3
        csr_write(CSR_MTLB_CMD,     CMD_FLUSH_ASID);
        csr_write(CSR_MTLB_ENTRYHI, 32'h0001_0003);
        csr_write(CSR_MTLB_CMD,     CMD_TLBP);
        csr_read(CSR_MTLB_INDEX, r0);
        if (r0[31] !== 1'b1) begin $display("FAIL: FLUSH_ASID missed slot 2"); $fatal(1); end

        // Global KSEG2 slot 0 still hits under ASID=3
        csr_write(CSR_MTLB_ENTRYHI, 32'hC000_2003);
        csr_write(CSR_MTLB_CMD,     CMD_TLBP);
        csr_read(CSR_MTLB_INDEX, r0);
        if (r0 !== 32'd0) begin $display("FAIL: FLUSH_ASID dropped G=1 slot 0: %08x", r0); $fatal(1); end

        // ASID=4 slot 1 still hits
        csr_write(CSR_MTLB_ENTRYHI, 32'h0002_0004);
        csr_write(CSR_MTLB_CMD,     CMD_TLBP);
        csr_read(CSR_MTLB_INDEX, r0);
        if (r0 !== 32'd1) begin $display("FAIL: FLUSH_ASID dropped ASID=4 slot 1: %08x", r0); $fatal(1); end

        // FLUSH_NONGB keeps G=1 slot 0, drops slot 1
        csr_write(CSR_MTLB_CMD, CMD_FLUSH_NONGB);
        csr_write(CSR_MTLB_ENTRYHI, 32'h0002_0004);
        csr_write(CSR_MTLB_CMD, CMD_TLBP);
        csr_read(CSR_MTLB_INDEX, r0);
        if (r0[31] !== 1'b1) begin $display("FAIL: FLUSH_NONGB kept non-global slot 1"); $fatal(1); end
        csr_write(CSR_MTLB_ENTRYHI, 32'hC000_2004);
        csr_write(CSR_MTLB_CMD, CMD_TLBP);
        csr_read(CSR_MTLB_INDEX, r0);
        if (r0 !== 32'd0) begin $display("FAIL: FLUSH_NONGB dropped G=1 slot 0"); $fatal(1); end

        // Also TLBR of flushed slot 1 must show V=0
        csr_write(CSR_MTLB_INDEX, 32'd1);
        csr_write(CSR_MTLB_CMD,   CMD_TLBR);
        csr_read(CSR_MTLB_ENTRYLO, r1);
        if (r1[0] !== 1'b0) begin $display("FAIL: TLBR of flushed slot 1 still has V=1: %08x", r1); $fatal(1); end

        // FLUSH_ALL drops G=1 slot 0 too
        csr_write(CSR_MTLB_CMD, CMD_FLUSH_ALL);
        csr_write(CSR_MTLB_CMD, CMD_TLBP);
        csr_read(CSR_MTLB_INDEX, r0);
        if (r0[31] !== 1'b1) begin $display("FAIL: FLUSH_ALL kept slot 0"); $fatal(1); end

        // 10. TLBWR places into [WIRED..63]
        csr_write(CSR_MTLB_ENTRYHI, 32'h0005_0007);
        csr_write(CSR_MTLB_ENTRYLO, 32'h4050_0000 | FL_C | FL_U | FL_R | FL_V);
        csr_write(CSR_MTLB_CMD,     CMD_TLBWR);
        csr_write(CSR_MTLB_CMD,     CMD_TLBP);
        csr_read(CSR_MTLB_INDEX, r0);
        if (r0[31] !== 1'b0 || r0[5:0] < 6'd6) begin
            $display("FAIL: TLBWR idx=%08x", r0); $fatal(1);
        end

        // 11. 64-entry high slot (63), 4-entry micro-ITLB (0-cycle), and 4-entry micro-DTLB (1-cycle)
        csr_write(CSR_MTLB_CMD, CMD_FLUSH_ALL);
        for (k = 0; k < 4; k = k + 1) begin
            csr_write(CSR_MTLB_INDEX,   (k == 3) ? 32'd63 : k);
            csr_write(CSR_MTLB_ENTRYHI, ((32'h0003_0 + k) << 12) | 32'h009);
            csr_write(CSR_MTLB_ENTRYLO, ((32'h4060_0 + k) << 12) | FL_C | FL_U | FL_R | FL_W | FL_X | FL_D | FL_V);
            csr_write(CSR_MTLB_CMD,     CMD_TLBWI);
        end
        // Probe slot 63
        csr_write(CSR_MTLB_ENTRYHI, 32'h0003_3009);
        csr_write(CSR_MTLB_CMD,     CMD_TLBP);
        csr_read(CSR_MTLB_INDEX, r0);
        if (r0 !== 32'd63) begin $display("FAIL: slot 63 probe idx=%08x", r0); $fatal(1); end
        // Warm 4 micro-ITLB and 4 micro-DTLB entries
        for (k = 0; k < 4; k = k + 1) begin
            check_i(((32'h0003_0 + k) << 12) | 32'h010, 1'b0, 1'b0, 1'b0, ((32'h4060_0 + k) << 12) | 32'h010, REASON_NONE, "utlb_i_fill");
            check_d(((32'h0003_0 + k) << 12) | 32'h020, 1'b0, 1'b1, 1'b0, 1'b0, ((32'h4060_0 + k) << 12) | 32'h020, REASON_NONE, "utlb_d_fill");
        end
        // Re-verify all 4 entries: secondary slots promote in 1 cycle, then hit in 0 cycles
        for (k = 0; k < 4; k = k + 1) begin
            check_i(((32'h0003_0 + k) << 12) | 32'h110, 1'b0, 1'b0, 1'b0, ((32'h4060_0 + k) << 12) | 32'h110, REASON_NONE, "utlb_i_prom4");
            check_i(((32'h0003_0 + k) << 12) | 32'h120, 1'b0, 1'b1, 1'b0, ((32'h4060_0 + k) << 12) | 32'h120, REASON_NONE, "utlb_i_mru4");
            check_d(((32'h0003_0 + k) << 12) | 32'h220, 1'b0, 1'b1, 1'b1, 1'b0, ((32'h4060_0 + k) << 12) | 32'h220, REASON_NONE, "utlb_d_hit4");
        end

        $display("PASS: tb_mmu_tlb verified 64-entry LUTRAM CSRs, 4-entry uTLB I/D, D-res, segments, permissions, and flush.");
        $finish;
    end

endmodule
