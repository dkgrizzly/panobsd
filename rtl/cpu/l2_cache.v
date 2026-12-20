// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBSD Unified Write-Back, Write-Allocate L2 Cache
// Sits behind L1 I-Cache and L1 D-Cache on the registered memory bus.

`timescale 1ns / 1ps

module l2_cache #(
    parameter integer MEM_ADDR_W = 27,
    parameter integer INDEX_BITS = 13
) (
    input  wire                  clk,
    input  wire                  rst_n,

    // Flush D-side control (validates/writes back dirty lines)
    input  wire                  flush_d,

    // L1 D-Cache Slave Interface
    input  wire                  dc_mem_req,
    input  wire                  dc_mem_we,
    input  wire                  dc_mem_burst,
    input  wire                  dc_mem_uncached,
    input  wire [MEM_ADDR_W-1:2] dc_mem_addr,
    input  wire [31:0]           dc_mem_wdata,
    input  wire [3:0]            dc_mem_wstrb,
    output wire [31:0]           dc_mem_rdata,
    output wire                  dc_mem_rvalid,
    output wire                  dc_mem_ready,

    // L1 I-Cache Slave Interface
    input  wire                  ic_mem_req,
    input  wire [MEM_ADDR_W-1:2] ic_mem_addr,
    output wire [31:0]           ic_mem_rdata,
    output wire                  ic_mem_rvalid,
    output wire                  ic_mem_ready,

    // Downstream Memory Bus Master (to AHB arbiter / DDR2)
    output reg                   mem_req,
    output reg                   mem_we,
    output reg                   mem_burst,
    output reg  [MEM_ADDR_W-1:2] mem_addr,
    output wire [31:0]           mem_wdata,
    output reg  [3:0]            mem_wstrb,
    input  wire [31:0]           mem_rdata,
    input  wire                  mem_rvalid,
    input  wire                  mem_ready
);

    localparam integer NUM_LINES  = (1 << INDEX_BITS);
    localparam integer DATA_WORDS = (1 << (INDEX_BITS + 2));
    localparam integer TAG_W      = MEM_ADDR_W - (INDEX_BITS + 4);

    // 128 KB (at INDEX_BITS=13) stored as 4 byte-wide BRAM banks (single port)
    (* ram_style = "block" *) reg [7:0] data_b0 [0:DATA_WORDS-1];
    (* ram_style = "block" *) reg [7:0] data_b1 [0:DATA_WORDS-1];
    (* ram_style = "block" *) reg [7:0] data_b2 [0:DATA_WORDS-1];
    (* ram_style = "block" *) reg [7:0] data_b3 [0:DATA_WORDS-1];

    // Metadata BRAM: {valid, dirty, tag[TAG_W-1:0]}
    (* ram_style = "block" *) reg [TAG_W+1:0] meta_mem [0:NUM_LINES-1];

    localparam [3:0]
        ST_INIT       = 4'd0,
        ST_IDLE       = 4'd1,
        ST_TAG_CHK    = 4'd2,
        ST_HIT_STREAM = 4'd3,
        ST_WB_RD      = 4'd4,
        ST_WB_WR      = 4'd5,
        ST_FILL_REQ   = 4'd6,
        ST_FILL_WAIT  = 4'd7,
        ST_UNC_REQ    = 4'd8,
        ST_UNC_WAIT   = 4'd9,
        ST_FLUSH_RD   = 4'd10,
        ST_FLUSH_CHK  = 4'd11;

    localparam [1:0]
        NEXT_UNC     = 2'd0,
        NEXT_FILL_RD = 2'd1,
        NEXT_FILL_WR = 2'd2,
        NEXT_FLUSH   = 2'd3;

    reg [3:0]            state = ST_INIT;
    reg [INDEX_BITS-1:0] init_idx = {INDEX_BITS{1'b0}};
    reg [INDEX_BITS-1:0] flush_idx = {INDEX_BITS{1'b0}};
    reg                  flush_pend = 1'b0;

    // Latched active L1 request
    reg                  cur_is_ic    = 1'b0;
    reg                  cur_we       = 1'b0;
    reg                  cur_burst    = 1'b0;
    reg                  cur_uncached = 1'b0;
    reg [MEM_ADDR_W-1:2] cur_addr     = {(MEM_ADDR_W-2){1'b0}};
    reg [31:0]           cur_wdata    = 32'd0;
    reg [3:0]            cur_wstrb    = 4'b0000;

    wire [INDEX_BITS-1:0] cur_idx = cur_addr[INDEX_BITS+3:4];
    wire [TAG_W-1:0]      cur_tag = cur_addr[MEM_ADDR_W-1:INDEX_BITS+4];
    wire [1:0]            cur_off = cur_addr[3:2];

    wire [INDEX_BITS-1:0] dc_in_idx = dc_mem_addr[INDEX_BITS+3:4];
    wire [INDEX_BITS-1:0] ic_in_idx = ic_mem_addr[INDEX_BITS+3:4];

    // Writeback / fill / hit streaming state
    reg [TAG_W-1:0]      wb_tag    = {TAG_W{1'b0}};
    reg [INDEX_BITS-1:0] wb_idx    = {INDEX_BITS{1'b0}};
    reg [1:0]            wb_beat   = 2'd0;
    reg [1:0]            wb_next   = NEXT_UNC;
    reg [1:0]            fill_beat = 2'd0;
    reg [1:0]            hit_beat  = 2'd0;
    reg                  hit_last  = 1'b0;

    // Registered L1 hit responses
    reg hit_dc_ready_q  = 1'b0;
    reg hit_ic_ready_q  = 1'b0;
    reg hit_dc_rvalid_q = 1'b0;
    reg hit_ic_rvalid_q = 1'b0;

    // Single-port BRAM read outputs
    reg [7:0]       dmem_rdata_b0 = 8'd0;
    reg [7:0]       dmem_rdata_b1 = 8'd0;
    reg [7:0]       dmem_rdata_b2 = 8'd0;
    reg [7:0]       dmem_rdata_b3 = 8'd0;
    wire [31:0]     dmem_rdata = {dmem_rdata_b3, dmem_rdata_b2, dmem_rdata_b1, dmem_rdata_b0};
    reg [TAG_W+1:0] meta_q = {(TAG_W+2){1'b0}};

    wire            line_valid = meta_q[TAG_W+1];
    wire            line_dirty = meta_q[TAG_W];
    wire [TAG_W-1:0] line_tag  = meta_q[TAG_W-1:0];
    wire            tag_hit    = line_valid && (line_tag == cur_tag);

    wire ready_guard = hit_dc_ready_q || hit_ic_ready_q;

    // Combinational BRAM port controls
    reg [INDEX_BITS+1:0] dmem_addr;
    reg [3:0]            dmem_we;
    reg [31:0]           dmem_wdata;

    reg [INDEX_BITS-1:0] meta_addr;
    reg                  meta_we;
    reg [TAG_W+1:0]      meta_wdata;

    wire fill_rvalid_beat = (state == ST_FILL_REQ || state == ST_FILL_WAIT) && mem_rvalid;
    wire [31:0] fill_merged_word = {
        (cur_we && (fill_beat == cur_off) && cur_wstrb[3]) ? cur_wdata[31:24] : mem_rdata[31:24],
        (cur_we && (fill_beat == cur_off) && cur_wstrb[2]) ? cur_wdata[23:16] : mem_rdata[23:16],
        (cur_we && (fill_beat == cur_off) && cur_wstrb[1]) ? cur_wdata[15:8]  : mem_rdata[15:8],
        (cur_we && (fill_beat == cur_off) && cur_wstrb[0]) ? cur_wdata[7:0]   : mem_rdata[7:0]
    };

    always @(*) begin
        dmem_addr  = {cur_idx, 2'b00};
        dmem_we    = 4'b0000;
        dmem_wdata = 32'd0;

        if (state == ST_TAG_CHK) begin
            if (!cur_is_ic && cur_we && !cur_uncached && tag_hit) begin
                dmem_addr  = {cur_idx, cur_off};
                dmem_we    = cur_wstrb;
                dmem_wdata = cur_wdata;
            end else begin
                dmem_addr  = {cur_idx, 2'b00};
            end
        end else if (state == ST_HIT_STREAM) begin
            dmem_addr = {cur_idx, hit_beat};
        end else if (state == ST_WB_RD || state == ST_WB_WR) begin
            dmem_addr = {wb_idx, wb_beat};
        end else if (fill_rvalid_beat) begin
            dmem_addr  = {cur_idx, fill_beat};
            dmem_we    = 4'b1111;
            dmem_wdata = fill_merged_word;
        end
    end

    always @(*) begin
        meta_addr  = cur_idx;
        meta_we    = 1'b0;
        meta_wdata = {(TAG_W+2){1'b0}};

        if (state == ST_INIT) begin
            meta_addr  = init_idx;
            meta_we    = 1'b1;
            meta_wdata = {(TAG_W+2){1'b0}};
        end else if (state == ST_IDLE && !flush_pend && !ready_guard) begin
            if (dc_mem_req)
                meta_addr = dc_in_idx;
            else if (ic_mem_req)
                meta_addr = ic_in_idx;
        end else if (state == ST_TAG_CHK) begin
            if (!cur_is_ic && cur_uncached) begin
                if (tag_hit && !line_dirty && cur_we) begin
                    meta_addr  = cur_idx;
                    meta_we    = 1'b1;
                    meta_wdata = {(TAG_W+2){1'b0}};
                end
            end else if (!cur_is_ic && cur_we && tag_hit) begin
                meta_addr  = cur_idx;
                meta_we    = 1'b1;
                meta_wdata = {1'b1, 1'b1, cur_tag};
            end
        end else if (state == ST_WB_WR && mem_ready && (wb_beat == 2'd3)) begin
            if (wb_next == NEXT_UNC || wb_next == NEXT_FLUSH) begin
                meta_addr  = wb_idx;
                meta_we    = 1'b1;
                meta_wdata = {(TAG_W+2){1'b0}};
            end
        end else if (fill_rvalid_beat && (fill_beat == 2'd3)) begin
            meta_addr  = cur_idx;
            meta_we    = 1'b1;
            meta_wdata = {1'b1, cur_we, cur_tag};
        end else if (state == ST_FLUSH_RD) begin
            meta_addr = flush_idx;
        end else if (state == ST_FLUSH_CHK) begin
            if (line_valid && !line_dirty) begin
                meta_addr  = flush_idx;
                meta_we    = 1'b1;
                meta_wdata = {(TAG_W+2){1'b0}};
            end
        end
    end

    always @(posedge clk) begin
        if (dmem_we[0]) data_b0[dmem_addr] <= dmem_wdata[7:0];
        else            dmem_rdata_b0      <= data_b0[dmem_addr];

        if (dmem_we[1]) data_b1[dmem_addr] <= dmem_wdata[15:8];
        else            dmem_rdata_b1      <= data_b1[dmem_addr];

        if (dmem_we[2]) data_b2[dmem_addr] <= dmem_wdata[23:16];
        else            dmem_rdata_b2      <= data_b2[dmem_addr];

        if (dmem_we[3]) data_b3[dmem_addr] <= dmem_wdata[31:24];
        else            dmem_rdata_b3      <= data_b3[dmem_addr];

        if (meta_we)
            meta_mem[meta_addr] <= meta_wdata;
        else
            meta_q <= meta_mem[meta_addr];
    end

    // L1 Slave Responses
    wire fwd_fill_rvalid = fill_rvalid_beat && !cur_we;
    wire fwd_unc_rvalid  = (state == ST_UNC_REQ || state == ST_UNC_WAIT) && !cur_we && mem_rvalid;

    assign dc_mem_ready =
        hit_dc_ready_q ||
        (state == ST_FILL_REQ && !cur_is_ic && !cur_we && mem_ready) ||
        (state == ST_UNC_REQ  && !cur_is_ic && mem_ready);

    assign dc_mem_rvalid =
        hit_dc_rvalid_q ||
        (fwd_fill_rvalid && !cur_is_ic) ||
        (fwd_unc_rvalid  && !cur_is_ic);

    assign dc_mem_rdata = hit_dc_rvalid_q ? dmem_rdata : mem_rdata;

    assign ic_mem_ready =
        hit_ic_ready_q ||
        (state == ST_FILL_REQ && cur_is_ic && mem_ready);

    assign ic_mem_rvalid =
        hit_ic_rvalid_q ||
        (fwd_fill_rvalid && cur_is_ic);

    assign ic_mem_rdata = hit_ic_rvalid_q ? dmem_rdata : mem_rdata;

    assign mem_wdata = (state == ST_WB_WR) ? dmem_rdata : cur_wdata;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            state           <= ST_INIT;
            init_idx        <= {INDEX_BITS{1'b0}};
            flush_idx       <= {INDEX_BITS{1'b0}};
            flush_pend      <= 1'b0;
            cur_is_ic       <= 1'b0;
            cur_we          <= 1'b0;
            cur_burst       <= 1'b0;
            cur_uncached    <= 1'b0;
            cur_addr        <= {(MEM_ADDR_W-2){1'b0}};
            cur_wdata       <= 32'd0;
            cur_wstrb       <= 4'b0000;
            wb_tag          <= {TAG_W{1'b0}};
            wb_idx          <= {INDEX_BITS{1'b0}};
            wb_beat         <= 2'd0;
            wb_next         <= NEXT_UNC;
            fill_beat       <= 2'd0;
            hit_beat        <= 2'd0;
            hit_last        <= 1'b0;
            hit_dc_ready_q  <= 1'b0;
            hit_ic_ready_q  <= 1'b0;
            hit_dc_rvalid_q <= 1'b0;
            hit_ic_rvalid_q <= 1'b0;
            mem_req         <= 1'b0;
            mem_we          <= 1'b0;
            mem_burst       <= 1'b0;
            mem_addr        <= {(MEM_ADDR_W-2){1'b0}};
            mem_wstrb       <= 4'b0000;
        end else begin
            if (flush_d)
                flush_pend <= 1'b1;

            hit_dc_ready_q  <= 1'b0;
            hit_ic_ready_q  <= 1'b0;
            hit_dc_rvalid_q <= 1'b0;
            hit_ic_rvalid_q <= 1'b0;

            case (state)
                ST_INIT: begin
                    if (init_idx == (NUM_LINES - 1)) begin
                        init_idx <= {INDEX_BITS{1'b0}};
                        state    <= ST_IDLE;
                    end else begin
                        init_idx <= init_idx + {{(INDEX_BITS-1){1'b0}}, 1'b1};
                    end
                end

                ST_IDLE: begin
                    mem_req   <= 1'b0;
                    mem_we    <= 1'b0;
                    mem_burst <= 1'b0;
                    if (flush_pend) begin
                        flush_pend <= 1'b0;
                        flush_idx  <= {INDEX_BITS{1'b0}};
                        state      <= ST_FLUSH_RD;
                    end else if (!ready_guard && dc_mem_req) begin
                        cur_is_ic    <= 1'b0;
                        cur_we       <= dc_mem_we;
                        cur_burst    <= dc_mem_burst;
                        cur_uncached <= dc_mem_uncached;
                        cur_addr     <= dc_mem_addr;
                        cur_wdata    <= dc_mem_wdata;
                        cur_wstrb    <= dc_mem_wstrb;
                        state        <= ST_TAG_CHK;
                    end else if (!ready_guard && ic_mem_req) begin
                        cur_is_ic    <= 1'b1;
                        cur_we       <= 1'b0;
                        cur_burst    <= 1'b1;
                        cur_uncached <= 1'b0;
                        cur_addr     <= ic_mem_addr;
                        cur_wdata    <= 32'd0;
                        cur_wstrb    <= 4'b0000;
                        state        <= ST_TAG_CHK;
                    end
                end

                ST_TAG_CHK: begin
                    if (!cur_is_ic && cur_uncached) begin
                        if (tag_hit && line_dirty) begin
                            wb_tag  <= line_tag;
                            wb_idx  <= cur_idx;
                            wb_beat <= 2'd0;
                            wb_next <= NEXT_UNC;
                            state   <= ST_WB_RD;
                        end else begin
                            mem_req   <= 1'b1;
                            mem_we    <= cur_we;
                            mem_burst <= 1'b0;
                            mem_addr  <= cur_addr;
                            mem_wstrb <= cur_wstrb;
                            state     <= ST_UNC_REQ;
                        end
                    end else if (!cur_is_ic && cur_we) begin
                        if (tag_hit) begin
                            hit_dc_ready_q <= 1'b1;
                            state          <= ST_IDLE;
                        end else if (line_valid && line_dirty) begin
                            wb_tag  <= line_tag;
                            wb_idx  <= cur_idx;
                            wb_beat <= 2'd0;
                            wb_next <= NEXT_FILL_WR;
                            state   <= ST_WB_RD;
                        end else begin
                            mem_req   <= 1'b1;
                            mem_we    <= 1'b0;
                            mem_burst <= 1'b1;
                            mem_addr  <= {cur_tag, cur_idx, 2'b00};
                            mem_wstrb <= 4'b0000;
                            fill_beat <= 2'd0;
                            state     <= ST_FILL_REQ;
                        end
                    end else begin
                        // Cached 4-word read (I-Cache or D-Cache)
                        if (tag_hit) begin
                            if (cur_is_ic) begin
                                hit_ic_ready_q  <= 1'b1;
                                hit_ic_rvalid_q <= 1'b1;
                            end else begin
                                hit_dc_ready_q  <= 1'b1;
                                hit_dc_rvalid_q <= 1'b1;
                            end
                            hit_beat <= 2'd1;
                            hit_last <= 1'b0;
                            state    <= ST_HIT_STREAM;
                        end else if (line_valid && line_dirty) begin
                            wb_tag  <= line_tag;
                            wb_idx  <= cur_idx;
                            wb_beat <= 2'd0;
                            wb_next <= NEXT_FILL_RD;
                            state   <= ST_WB_RD;
                        end else begin
                            mem_req   <= 1'b1;
                            mem_we    <= 1'b0;
                            mem_burst <= 1'b1;
                            mem_addr  <= {cur_tag, cur_idx, 2'b00};
                            mem_wstrb <= 4'b0000;
                            fill_beat <= 2'd0;
                            state     <= ST_FILL_REQ;
                        end
                    end
                end

                ST_HIT_STREAM: begin
                    if (hit_last) begin
                        state <= ST_IDLE;
                    end else begin
                        if (cur_is_ic)
                            hit_ic_rvalid_q <= 1'b1;
                        else
                            hit_dc_rvalid_q <= 1'b1;

                        if (hit_beat == 2'd3)
                            hit_last <= 1'b1;
                        else
                            hit_beat <= hit_beat + 2'd1;
                    end
                end

                ST_WB_RD: begin
                    mem_req   <= 1'b1;
                    mem_we    <= 1'b1;
                    mem_burst <= 1'b0;
                    mem_addr  <= {wb_tag, wb_idx, wb_beat};
                    mem_wstrb <= 4'b1111;
                    state     <= ST_WB_WR;
                end

                ST_WB_WR: begin
                    if (mem_ready) begin
                        if (wb_beat != 2'd3) begin
                            mem_req <= 1'b0;
                            mem_we  <= 1'b0;
                            wb_beat <= wb_beat + 2'd1;
                            state   <= ST_WB_RD;
                        end else begin
                            case (wb_next)
                                NEXT_UNC: begin
                                    mem_req   <= 1'b1;
                                    mem_we    <= cur_we;
                                    mem_burst <= 1'b0;
                                    mem_addr  <= cur_addr;
                                    mem_wstrb <= cur_wstrb;
                                    state     <= ST_UNC_REQ;
                                end
                                NEXT_FILL_RD, NEXT_FILL_WR: begin
                                    mem_req   <= 1'b1;
                                    mem_we    <= 1'b0;
                                    mem_burst <= 1'b1;
                                    mem_addr  <= {cur_tag, cur_idx, 2'b00};
                                    mem_wstrb <= 4'b0000;
                                    fill_beat <= 2'd0;
                                    state     <= ST_FILL_REQ;
                                end
                                NEXT_FLUSH: begin
                                    mem_req <= 1'b0;
                                    mem_we  <= 1'b0;
                                    if (flush_idx == (NUM_LINES - 1)) begin
                                        state <= ST_IDLE;
                                    end else begin
                                        flush_idx <= flush_idx + {{(INDEX_BITS-1){1'b0}}, 1'b1};
                                        state     <= ST_FLUSH_RD;
                                    end
                                end
                            endcase
                        end
                    end
                end

                ST_FILL_REQ: begin
                    if (mem_ready) begin
                        mem_req <= 1'b0;
                        state   <= ST_FILL_WAIT;
                    end
                    if (mem_rvalid) begin
                        if (fill_beat == 2'd3) begin
                            mem_req <= 1'b0;
                            if (cur_we)
                                hit_dc_ready_q <= 1'b1;
                            state <= ST_IDLE;
                        end else begin
                            fill_beat <= fill_beat + 2'd1;
                        end
                    end
                end

                ST_FILL_WAIT: begin
                    if (mem_rvalid) begin
                        if (fill_beat == 2'd3) begin
                            if (cur_we)
                                hit_dc_ready_q <= 1'b1;
                            state <= ST_IDLE;
                        end else begin
                            fill_beat <= fill_beat + 2'd1;
                        end
                    end
                end

                ST_UNC_REQ: begin
                    if (mem_ready) begin
                        mem_req <= 1'b0;
                        mem_we  <= 1'b0;
                        if (cur_we) begin
                            state <= ST_IDLE;
                        end else if (mem_rvalid) begin
                            state <= ST_IDLE;
                        end else begin
                            state <= ST_UNC_WAIT;
                        end
                    end else if (!cur_we && mem_rvalid) begin
                        mem_req <= 1'b0;
                        state   <= ST_IDLE;
                    end
                end

                ST_UNC_WAIT: begin
                    if (mem_rvalid)
                        state <= ST_IDLE;
                end

                ST_FLUSH_RD: begin
                    state <= ST_FLUSH_CHK;
                end

                ST_FLUSH_CHK: begin
                    if (line_valid && line_dirty) begin
                        wb_tag  <= line_tag;
                        wb_idx  <= flush_idx;
                        wb_beat <= 2'd0;
                        wb_next <= NEXT_FLUSH;
                        state   <= ST_WB_RD;
                    end else if (flush_idx == (NUM_LINES - 1)) begin
                        state <= ST_IDLE;
                    end else begin
                        flush_idx <= flush_idx + {{(INDEX_BITS-1){1'b0}}, 1'b1};
                        state     <= ST_FLUSH_RD;
                    end
                end

                default: state <= ST_IDLE;
            endcase
        end
    end

endmodule
