/* SOFT.H  the reference picture of the test bench (soft.c) */
void soft_open(const char* path);
u32 soft_chr_dma(u32 ctrl, u32 dst, u32 src);
void soft_color_dma(u32 src, u32 dst, u32 count, u32 fade);
void soft_draw(const char* ppm, s32 stats);
void soft_rom_read(u32 ofs, u8* dst, u32 bytes);
extern u8 soft_out[224][512][3];
void vbench_compare(const u8 (*want)[512][3], u32* any, u32* far, const char* diff);
