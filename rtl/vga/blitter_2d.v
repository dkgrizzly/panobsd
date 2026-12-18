// SPDX-License-Identifier: GPL-3.0-or-later
// PanoVNC Hardware 2D Blitter (FillRect & Overlap-Safe CopyRect for RGB565 / XRGB8888)

`timescale 1ns / 1ps

module blitter_2d #(
    parameter integer MEM_ADDR_W = 25,
    parameter integer WIDE_FILL  = 0
) (
    input  wire                  clk,
    input  wire                  rst_n,

    // Control Interface (from video_ctrl registers)
    input  wire                  cmd_go,
    input  wire [1:0]            cmd_op,       // 2'd1 = FILLRECT, 2'd2 = COPYRECT
    input  wire                  fmt_rgb888,   // 0 = RGB565 (16bpp), 1 = XRGB8888 (32bpp)
    input  wire                  fmt_pal8,     // 1 = 8bpp paletted (overrides fmt_rgb888)
    input  wire [MEM_ADDR_W-1:0] dst_base,
    input  wire [MEM_ADDR_W-1:0] src_base,
    input  wire [15:0]           pitch,        // Bytes per framebuffer row
    input  wire [11:0]           src_x,
    input  wire [11:0]           src_y,
    input  wire [11:0]           dst_x,
    input  wire [11:0]           dst_y,
    input  wire [11:0]           width,
    input  wire [11:0]           height,
    input  wire [31:0]           fill_color,
    input  wire                  pause_req,

    output reg                   busy,
    output reg                   done_pulse,

    // Master Memory Interface (to ahb_interconnect ARB_BLIT)
    output reg                   blit_mem_req,
    output reg                   blit_mem_we,
    output reg                   blit_mem_burst,
    output reg  [1:0]            blit_mem_stream,
    output reg  [MEM_ADDR_W-1:2] blit_mem_addr,
    output reg  [31:0]           blit_mem_wdata,
    output reg  [3:0]            blit_mem_wstrb,
    input  wire [31:0]           blit_mem_rdata,
    input  wire                  blit_mem_rvalid,
    input  wire                  blit_mem_ready
);

    localparam [1:0]
        OP_FILL = 2'd1,
        OP_COPY = 2'd2;

    localparam [3:0]
        ST_IDLE      = 4'd0,
        ST_PREP      = 4'd1,
        ST_ROW_START = 4'd2,
        ST_FILL_WAIT = 4'd3,
        ST_COPY_NEXT = 4'd4,
        ST_RD_REQ    = 4'd5,
        ST_RD_WAIT   = 4'd6,
        ST_WR_WAIT   = 4'd7,
        ST_ROW_NEXT  = 4'd8;

    reg [3:0]            state = ST_IDLE;

    // Latched command parameters
    reg [1:0]            op_r       = 2'd0;
    reg                  fmt_r      = 1'b0;
    reg                  fmt8_r     = 1'b0;
    reg [MEM_ADDR_W-1:0] dst_base_r = {MEM_ADDR_W{1'b0}};
    reg [MEM_ADDR_W-1:0] src_base_r = {MEM_ADDR_W{1'b0}};
    reg [15:0]           pitch_r    = 16'd0;
    reg [11:0]           src_x_r    = 12'd0;
    reg [11:0]           src_y_r    = 12'd0;
    reg [11:0]           dst_x_r    = 12'd0;
    reg [11:0]           dst_y_r    = 12'd0;
    reg [11:0]           w_r        = 12'd0;
    reg [11:0]           h_r        = 12'd0;
    reg [31:0]           color_r    = 32'd0;
    reg                  rev_y      = 1'b0;
    reg                  rev_x      = 1'b0;

    // Row & pixel state
    reg [MEM_ADDR_W-1:0] row_src_byte = {MEM_ADDR_W{1'b0}};
    reg [MEM_ADDR_W-1:0] row_dst_byte = {MEM_ADDR_W{1'b0}};
    reg [MEM_ADDR_W-1:0] cur_src_byte = {MEM_ADDR_W{1'b0}};
    reg [MEM_ADDR_W-1:0] cur_dst_byte = {MEM_ADDR_W{1'b0}};
    reg [11:0]           rows_rem     = 12'd0;
    reg [11:0]           pix_rem      = 12'd0;
    reg [11:0]           cur_step_pix = 12'd0;
    reg [9:0]            cur_step_bytes = 10'd0;

    // Copy buffer (4 words for burst or 1 word for single read)
    reg [31:0]           sbuf [0:3];
    reg                  copy_is_burst   = 1'b0;
    reg                  copy_single_p16 = 1'b0; // RGB565 unaligned/odd single halfword
    reg                  copy_single_p8  = 1'b0; // RGB332 unaligned/tail single byte
    reg [1:0]            sbuf_rd_idx     = 2'd0;
    reg [1:0]            sbuf_wr_idx     = 2'd0;
    reg                  rd_req_acked    = 1'b0;

    // Precomputed helpers for ST_PREP
    wire [27:0]           src_y_mul_28     = {16'd0, src_y_r} * {12'd0, pitch_r};
    wire [27:0]           dst_y_mul_28     = {16'd0, dst_y_r} * {12'd0, pitch_r};
    wire [27:0]           last_row_mul_28  = {16'd0, (h_r - 12'd1)} * {12'd0, pitch_r};
    wire [MEM_ADDR_W-1:0] ext_src_y_off    = src_y_mul_28[MEM_ADDR_W-1:0];
    wire [MEM_ADDR_W-1:0] ext_dst_y_off    = dst_y_mul_28[MEM_ADDR_W-1:0];
    wire [MEM_ADDR_W-1:0] ext_last_off     = last_row_mul_28[MEM_ADDR_W-1:0];
    wire [13:0]           src_x_bytes_14   = fmt8_r ? {2'b00, src_x_r} :
                                             (fmt_r ? {src_x_r, 2'b00} : {1'b0, src_x_r, 1'b0});
    wire [13:0]           dst_x_bytes_14   = fmt8_r ? {2'b00, dst_x_r} :
                                             (fmt_r ? {dst_x_r, 2'b00} : {1'b0, dst_x_r, 1'b0});
    wire [13:0]           last_pix_14      = fmt8_r ? {2'b00, (w_r - 12'd1)} :
                                             (fmt_r ? {(w_r - 12'd1), 2'b00} : {1'b0, (w_r - 12'd1), 1'b0});
    wire [MEM_ADDR_W-1:0] ext_src_x_off    = {{(MEM_ADDR_W-14){1'b0}}, src_x_bytes_14};
    wire [MEM_ADDR_W-1:0] ext_dst_x_off    = {{(MEM_ADDR_W-14){1'b0}}, dst_x_bytes_14};
    wire [MEM_ADDR_W-1:0] row_last_pix_off = {{(MEM_ADDR_W-14){1'b0}}, last_pix_14};
    wire [MEM_ADDR_W-1:0] ext_pitch        = {{(MEM_ADDR_W-16){1'b0}}, pitch_r};

    // Combinational fill step for current position
    wire [31:0] fill_word_val = fmt8_r ? {4{color_r[7:0]}} :
                                         (fmt_r ? color_r : {color_r[15:0], color_r[15:0]});
    wire [9:0]  dst_col       = cur_dst_byte[11:2];
    wire [11:0] rem_words     = fmt8_r ? {2'b00, pix_rem[11:2]} :
                                         (fmt_r ? pix_rem : {1'b0, pix_rem[11:1]});
    reg  [1:0]  fill_stream_next;
    reg  [3:0]  fill_wstrb_next;
    reg  [11:0] fill_pix_next;
    reg  [9:0]  fill_bytes_next;

    always @(*) begin
        fill_stream_next = 2'd0;
        if ((WIDE_FILL != 0) && (cur_dst_byte[3:0] == 4'b0000) &&
            (rem_words >= 12'd128) && (dst_col <= 10'd896)) begin
            fill_stream_next = 2'd2;
            fill_wstrb_next  = 4'b1111;
            fill_pix_next    = fmt8_r ? 12'd512 : (fmt_r ? 12'd128 : 12'd256);
            fill_bytes_next  = 10'd512;
        end else if ((WIDE_FILL != 0) && (cur_dst_byte[3:0] == 4'b0000) &&
                     (rem_words >= 12'd64) && (dst_col <= 10'd960)) begin
            fill_stream_next = 2'd1;
            fill_wstrb_next  = 4'b1111;
            fill_pix_next    = fmt8_r ? 12'd256 : (fmt_r ? 12'd64 : 12'd128);
            fill_bytes_next  = 10'd256;
        end else if ((WIDE_FILL != 0) && (cur_dst_byte[3:0] == 4'b0000) &&
                     (rem_words >= 12'd16) && (dst_col <= 10'd1008)) begin
            fill_stream_next = 2'd3;
            fill_wstrb_next  = 4'b1111;
            fill_pix_next    = fmt8_r ? 12'd64 : (fmt_r ? 12'd16 : 12'd32);
            fill_bytes_next  = 10'd64;
        end else if (fmt8_r) begin
            if ((cur_dst_byte[1:0] == 2'b00) && (pix_rem >= 12'd4)) begin
                fill_wstrb_next = 4'b1111;
                fill_pix_next   = 12'd4;
                fill_bytes_next = 10'd4;
            end else begin
                fill_wstrb_next = (4'b0001 << cur_dst_byte[1:0]);
                fill_pix_next   = 12'd1;
                fill_bytes_next = 10'd1;
            end
        end else if (fmt_r) begin
            fill_wstrb_next = 4'b1111;
            fill_pix_next   = 12'd1;
            fill_bytes_next = 10'd4;
        end else if (cur_dst_byte[1]) begin
            fill_wstrb_next = 4'b1100;
            fill_pix_next   = 12'd1;
            fill_bytes_next = 10'd2;
        end else if (pix_rem == 12'd1) begin
            fill_wstrb_next = 4'b0011;
            fill_pix_next   = 12'd1;
            fill_bytes_next = 10'd2;
        end else begin
            fill_wstrb_next = 4'b1111;
            fill_pix_next   = 12'd2;
            fill_bytes_next = 10'd4;
        end
    end

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            state           <= ST_IDLE;
            busy            <= 1'b0;
            done_pulse      <= 1'b0;
            blit_mem_req    <= 1'b0;
            blit_mem_we     <= 1'b0;
            blit_mem_burst  <= 1'b0;
            blit_mem_stream <= 2'd0;
            blit_mem_addr   <= {(MEM_ADDR_W-2){1'b0}};
            blit_mem_wdata  <= 32'd0;
            blit_mem_wstrb  <= 4'b0000;
            op_r            <= 2'd0;
            fmt_r           <= 1'b0;
            fmt8_r          <= 1'b0;
            dst_base_r      <= {MEM_ADDR_W{1'b0}};
            src_base_r      <= {MEM_ADDR_W{1'b0}};
            pitch_r         <= 16'd0;
            src_x_r         <= 12'd0;
            src_y_r         <= 12'd0;
            dst_x_r         <= 12'd0;
            dst_y_r         <= 12'd0;
            w_r             <= 12'd0;
            h_r             <= 12'd0;
            color_r         <= 32'd0;
            rev_y           <= 1'b0;
            rev_x           <= 1'b0;
            row_src_byte    <= {MEM_ADDR_W{1'b0}};
            row_dst_byte    <= {MEM_ADDR_W{1'b0}};
            cur_src_byte    <= {MEM_ADDR_W{1'b0}};
            cur_dst_byte    <= {MEM_ADDR_W{1'b0}};
            rows_rem        <= 12'd0;
            pix_rem         <= 12'd0;
            cur_step_pix    <= 12'd0;
            cur_step_bytes  <= 10'd0;
            copy_is_burst   <= 1'b0;
            copy_single_p16 <= 1'b0;
            copy_single_p8  <= 1'b0;
            sbuf_rd_idx     <= 2'd0;
            sbuf_wr_idx     <= 2'd0;
            rd_req_acked    <= 1'b0;
            sbuf[0]         <= 32'd0;
            sbuf[1]         <= 32'd0;
            sbuf[2]         <= 32'd0;
            sbuf[3]         <= 32'd0;
        end else begin
            done_pulse <= 1'b0;

            case (state)
                ST_IDLE: begin
                    blit_mem_req    <= 1'b0;
                    blit_mem_we     <= 1'b0;
                    blit_mem_burst  <= 1'b0;
                    blit_mem_stream <= 2'd0;
                    if (cmd_go) begin
                        if (width == 12'd0 || height == 12'd0 || (cmd_op != OP_FILL && cmd_op != OP_COPY)) begin
                            busy       <= 1'b0;
                            done_pulse <= 1'b1;
                        end else begin
                            op_r       <= cmd_op;
                            fmt_r      <= fmt_rgb888;
                            fmt8_r     <= fmt_pal8;
                            dst_base_r <= dst_base;
                            src_base_r <= src_base;
                            pitch_r    <= pitch;
                            src_x_r    <= src_x;
                            src_y_r    <= src_y;
                            dst_x_r    <= dst_x;
                            dst_y_r    <= dst_y;
                            w_r        <= width;
                            h_r        <= height;
                            color_r    <= fill_color;
                            rev_y      <= (cmd_op == OP_COPY) && (src_base == dst_base) && (src_y < dst_y);
                            rev_x      <= (cmd_op == OP_COPY) && (src_base == dst_base) && (src_y == dst_y) && (src_x < dst_x);
                            busy       <= 1'b1;
                            state      <= ST_PREP;
                        end
                    end
                end

                ST_PREP: begin
                    rows_rem <= h_r;
                    if (rev_y) begin
                        row_src_byte <= src_base_r + ext_src_y_off + ext_last_off + ext_src_x_off;
                        row_dst_byte <= dst_base_r + ext_dst_y_off + ext_last_off + ext_dst_x_off;
                    end else begin
                        row_src_byte <= src_base_r + ext_src_y_off + ext_src_x_off;
                        row_dst_byte <= dst_base_r + ext_dst_y_off + ext_dst_x_off;
                    end
                    state <= ST_ROW_START;
                end

                ST_ROW_START: begin
                    pix_rem <= w_r;
                    if (rev_x) begin
                        cur_src_byte <= row_src_byte + row_last_pix_off;
                        cur_dst_byte <= row_dst_byte + row_last_pix_off;
                    end else begin
                        cur_src_byte <= row_src_byte;
                        cur_dst_byte <= row_dst_byte;
                    end

                    if (op_r == OP_FILL) begin
                        state <= ST_FILL_WAIT;
                    end else begin
                        state <= ST_COPY_NEXT;
                    end
                end

                ST_FILL_WAIT: begin
                    if (!blit_mem_req) begin
                        if (pix_rem == 12'd0) begin
                            state <= ST_ROW_NEXT;
                        end else if (!pause_req) begin
                            blit_mem_req    <= 1'b1;
                            blit_mem_we     <= 1'b1;
                            blit_mem_burst  <= (fill_stream_next != 2'd0);
                            blit_mem_stream <= fill_stream_next;
                            blit_mem_addr   <= cur_dst_byte[MEM_ADDR_W-1:2];
                            blit_mem_wdata  <= fill_word_val;
                            blit_mem_wstrb  <= fill_wstrb_next;
                            cur_step_pix    <= fill_pix_next;
                            cur_step_bytes  <= fill_bytes_next;
                        end
                    end else if (blit_mem_ready) begin
                        blit_mem_req    <= 1'b0;
                        blit_mem_we     <= 1'b0;
                        blit_mem_burst  <= 1'b0;
                        blit_mem_stream <= 2'd0;
                        cur_dst_byte    <= cur_dst_byte + {{(MEM_ADDR_W-10){1'b0}}, cur_step_bytes};
                        pix_rem         <= pix_rem - cur_step_pix;
                        if (pix_rem == cur_step_pix)
                            state <= ST_ROW_NEXT;
                    end
                end

                ST_COPY_NEXT: begin
                    if (pix_rem == 12'd0) begin
                        state <= ST_ROW_NEXT;
                    end else if (!pause_req) begin
                        // Forward 4-word burst when aligned and enough pixels remain
                        if (!rev_x && (cur_src_byte[3:0] == 4'b0000) && (cur_dst_byte[1:0] == 2'b00) &&
                            ((fmt8_r && pix_rem >= 12'd16) ||
                             (!fmt8_r && fmt_r && pix_rem >= 12'd4) ||
                             (!fmt8_r && !fmt_r && pix_rem >= 12'd8))) begin
                            copy_is_burst   <= 1'b1;
                            copy_single_p16 <= 1'b0;
                            copy_single_p8  <= 1'b0;
                            cur_step_pix    <= fmt8_r ? 12'd16 : (fmt_r ? 12'd4 : 12'd8);
                            cur_step_bytes  <= 10'd16;
                            blit_mem_burst  <= 1'b1;
                        end else if (fmt8_r) begin
                            if (!rev_x && (cur_src_byte[1:0] == 2'b00) && (cur_dst_byte[1:0] == 2'b00) && (pix_rem >= 12'd4)) begin
                                copy_is_burst   <= 1'b0;
                                copy_single_p16 <= 1'b0;
                                copy_single_p8  <= 1'b0;
                                cur_step_pix    <= 12'd4;
                                cur_step_bytes  <= 10'd4;
                                blit_mem_burst  <= 1'b0;
                            end else begin
                                copy_is_burst   <= 1'b0;
                                copy_single_p16 <= 1'b0;
                                copy_single_p8  <= 1'b1;
                                cur_step_pix    <= 12'd1;
                                cur_step_bytes  <= 10'd1;
                                blit_mem_burst  <= 1'b0;
                            end
                        end else if (fmt_r) begin
                            // XRGB8888 single word copy (forward or reverse)
                            copy_is_burst   <= 1'b0;
                            copy_single_p16 <= 1'b0;
                            copy_single_p8  <= 1'b0;
                            cur_step_pix    <= 12'd1;
                            cur_step_bytes  <= 10'd4;
                            blit_mem_burst  <= 1'b0;
                        end else if (!rev_x && (cur_src_byte[1] == 1'b0) && (cur_dst_byte[1] == 1'b0) && (pix_rem >= 12'd2)) begin
                            // RGB565 word-aligned pair forward copy
                            copy_is_burst   <= 1'b0;
                            copy_single_p16 <= 1'b0;
                            copy_single_p8  <= 1'b0;
                            cur_step_pix    <= 12'd2;
                            cur_step_bytes  <= 10'd4;
                            blit_mem_burst  <= 1'b0;
                        end else begin
                            // RGB565 single halfword copy (odd alignment, tail pixel, or rev_x)
                            copy_is_burst   <= 1'b0;
                            copy_single_p16 <= 1'b1;
                            copy_single_p8  <= 1'b0;
                            cur_step_pix    <= 12'd1;
                            cur_step_bytes  <= 10'd2;
                            blit_mem_burst  <= 1'b0;
                        end

                        blit_mem_req    <= 1'b1;
                        blit_mem_we     <= 1'b0;
                        blit_mem_stream <= 2'd0;
                        blit_mem_addr   <= cur_src_byte[MEM_ADDR_W-1:2];
                        sbuf_rd_idx   <= 2'd0;
                        sbuf_wr_idx   <= 2'd0;
                        rd_req_acked  <= 1'b0;
                        state         <= ST_RD_REQ;
                    end
                end

                ST_RD_REQ: begin
                    if (blit_mem_ready) begin
                        blit_mem_req   <= 1'b0;
                        blit_mem_burst <= 1'b0;
                        rd_req_acked   <= 1'b1;
                        state          <= ST_RD_WAIT;
                    end
                    if (blit_mem_rvalid) begin
                        sbuf[sbuf_rd_idx] <= blit_mem_rdata;
                        if (!copy_is_burst || sbuf_rd_idx == 2'd3) begin
                            if (blit_mem_ready) begin
                                sbuf_wr_idx <= 2'd0;
                                state       <= ST_WR_WAIT;
                            end
                        end else begin
                            sbuf_rd_idx <= sbuf_rd_idx + 2'd1;
                        end
                    end
                end

                ST_RD_WAIT: begin
                    if (blit_mem_rvalid) begin
                        sbuf[sbuf_rd_idx] <= blit_mem_rdata;
                        if (!copy_is_burst || sbuf_rd_idx == 2'd3) begin
                            sbuf_wr_idx <= 2'd0;
                            state       <= ST_WR_WAIT;
                        end else begin
                            sbuf_rd_idx <= sbuf_rd_idx + 2'd1;
                        end
                    end
                end

                ST_WR_WAIT: begin
                    if (!blit_mem_req) begin
                        if (!pause_req) begin
                            blit_mem_req    <= 1'b1;
                            blit_mem_we     <= 1'b1;
                            blit_mem_burst  <= 1'b0;
                            blit_mem_stream <= 2'd0;
                            blit_mem_addr  <= cur_dst_byte[MEM_ADDR_W-1:2] + {{(MEM_ADDR_W-4){1'b0}}, sbuf_wr_idx};
                            if (copy_single_p8) begin
                                case (cur_src_byte[1:0])
                                    2'd0: blit_mem_wdata <= {4{sbuf[0][7:0]}};
                                    2'd1: blit_mem_wdata <= {4{sbuf[0][15:8]}};
                                    2'd2: blit_mem_wdata <= {4{sbuf[0][23:16]}};
                                    default: blit_mem_wdata <= {4{sbuf[0][31:24]}};
                                endcase
                                blit_mem_wstrb <= (4'b0001 << cur_dst_byte[1:0]);
                            end else if (copy_single_p16) begin
                                if (cur_src_byte[1])
                                    blit_mem_wdata <= {sbuf[0][31:16], sbuf[0][31:16]};
                                else
                                    blit_mem_wdata <= {sbuf[0][15:0], sbuf[0][15:0]};
                                blit_mem_wstrb <= cur_dst_byte[1] ? 4'b1100 : 4'b0011;
                            end else begin
                                blit_mem_wdata <= sbuf[sbuf_wr_idx];
                                blit_mem_wstrb <= 4'b1111;
                            end
                        end
                    end else if (blit_mem_ready) begin
                        blit_mem_req <= 1'b0;
                        blit_mem_we  <= 1'b0;
                        if (copy_is_burst && sbuf_wr_idx != 2'd3) begin
                            sbuf_wr_idx <= sbuf_wr_idx + 2'd1;
                        end else begin
                            if (rev_x) begin
                                cur_src_byte <= cur_src_byte - {{(MEM_ADDR_W-10){1'b0}}, cur_step_bytes};
                                cur_dst_byte <= cur_dst_byte - {{(MEM_ADDR_W-10){1'b0}}, cur_step_bytes};
                            end else begin
                                cur_src_byte <= cur_src_byte + {{(MEM_ADDR_W-10){1'b0}}, cur_step_bytes};
                                cur_dst_byte <= cur_dst_byte + {{(MEM_ADDR_W-10){1'b0}}, cur_step_bytes};
                            end
                            pix_rem <= pix_rem - cur_step_pix;
                            state   <= ST_COPY_NEXT;
                        end
                    end
                end

                ST_ROW_NEXT: begin
                    if (rows_rem == 12'd1) begin
                        busy       <= 1'b0;
                        done_pulse <= 1'b1;
                        state      <= ST_IDLE;
                    end else begin
                        rows_rem <= rows_rem - 12'd1;
                        if (rev_y) begin
                            row_src_byte <= row_src_byte - ext_pitch;
                            row_dst_byte <= row_dst_byte - ext_pitch;
                        end else begin
                            row_src_byte <= row_src_byte + ext_pitch;
                            row_dst_byte <= row_dst_byte + ext_pitch;
                        end
                        state <= ST_ROW_START;
                    end
                end

                default: state <= ST_IDLE;
            endcase
        end
    end

endmodule
