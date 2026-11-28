!!FP2.0
#var float4 clamp0 :  : c[0] : 0 : 1
#var float4 clamp1 :  : c[1] : 1 : 1
#var float4 tex0Info :  : c[2] : 2 : 1
#var float4 tex1Info :  : c[3] : 3 : 1
#var float4 noiseP0 :  : c[4] : 4 : 1
#var float4 noiseP1 :  : c[5] : 5 : 1
#var float4 miscFlags0 :  : c[6] : 6 : 1
#var float4 miscFlags1 :  : c[7] : 7 : 1
#var float4 wrapConsts :  : c[8] : 8 : 1
#var float4 alphaConsts :  : c[9] : 9 : 1
#var float4 c0_a_rgb0 :  : c[10] : 10 : 1
#var float4 c0_a_rgb1 :  : c[11] : 11 : 1
#var float4 c0_a_rgb2 :  : c[12] : 12 : 1
#var float4 c0_a_rgb3 :  : c[13] : 13 : 1
#var float4 c0_a_alp0 :  : c[14] : 14 : 1
#var float4 c0_a_alp1 :  : c[15] : 15 : 1
#var float4 c0_a_alp2 :  : c[16] : 16 : 1
#var float4 c0_b_rgb0 :  : c[17] : 17 : 1
#var float4 c0_b_rgb1 :  : c[18] : 18 : 1
#var float4 c0_b_rgb2 :  : c[19] : 19 : 1
#var float4 c0_b_rgb3 :  : c[20] : 20 : 1
#var float4 c0_b_alp0 :  : c[21] : 21 : 1
#var float4 c0_b_alp1 :  : c[22] : 22 : 1
#var float4 c0_b_alp2 :  : c[23] : 23 : 1
#var float4 c0_c_rgb0 :  : c[24] : 24 : 1
#var float4 c0_c_rgb1 :  : c[25] : 25 : 1
#var float4 c0_c_rgb2 :  : c[26] : 26 : 1
#var float4 c0_c_rgb3 :  : c[27] : 27 : 1
#var float4 c0_c_alp0 :  : c[28] : 28 : 1
#var float4 c0_c_alp1 :  : c[29] : 29 : 1
#var float4 c0_c_alp2 :  : c[30] : 30 : 1
#var float4 c0_d_rgb0 :  : c[31] : 31 : 1
#var float4 c0_d_rgb1 :  : c[32] : 32 : 1
#var float4 c0_d_rgb2 :  : c[33] : 33 : 1
#var float4 c0_d_rgb3 :  : c[34] : 34 : 1
#var float4 c0_d_alp0 :  : c[35] : 35 : 1
#var float4 c0_d_alp1 :  : c[36] : 36 : 1
#var float4 c0_d_alp2 :  : c[37] : 37 : 1
#var float4 c1_a_rgb0 :  : c[38] : 38 : 1
#var float4 c1_a_rgb1 :  : c[39] : 39 : 1
#var float4 c1_a_rgb2 :  : c[40] : 40 : 1
#var float4 c1_a_rgb3 :  : c[41] : 41 : 1
#var float4 c1_a_alp0 :  : c[42] : 42 : 1
#var float4 c1_a_alp1 :  : c[43] : 43 : 1
#var float4 c1_a_alp2 :  : c[44] : 44 : 1
#var float4 c1_b_rgb0 :  : c[45] : 45 : 1
#var float4 c1_b_rgb1 :  : c[46] : 46 : 1
#var float4 c1_b_rgb2 :  : c[47] : 47 : 1
#var float4 c1_b_rgb3 :  : c[48] : 48 : 1
#var float4 c1_b_alp0 :  : c[49] : 49 : 1
#var float4 c1_b_alp1 :  : c[50] : 50 : 1
#var float4 c1_b_alp2 :  : c[51] : 51 : 1
#var float4 c1_c_rgb0 :  : c[52] : 52 : 1
#var float4 c1_c_rgb1 :  : c[53] : 53 : 1
#var float4 c1_c_rgb2 :  : c[54] : 54 : 1
#var float4 c1_c_rgb3 :  : c[55] : 55 : 1
#var float4 c1_c_alp0 :  : c[56] : 56 : 1
#var float4 c1_c_alp1 :  : c[57] : 57 : 1
#var float4 c1_c_alp2 :  : c[58] : 58 : 1
#var float4 c1_d_rgb0 :  : c[59] : 59 : 1
#var float4 c1_d_rgb1 :  : c[60] : 60 : 1
#var float4 c1_d_rgb2 :  : c[61] : 61 : 1
#var float4 c1_d_rgb3 :  : c[62] : 62 : 1
#var float4 c1_d_alp0 :  : c[63] : 63 : 1
#var float4 c1_d_alp1 :  : c[64] : 64 : 1
#var float4 c1_d_alp2 :  : c[65] : 65 : 1
#var float4 cyc2Flag :  : c[66] : 66 : 1
#var float4 grayColor :  : c[67] : 67 : 1
#var sampler2D texUnit0 : TEXUNIT0 : texunit 0 : 68 : 1
#var sampler2D texUnit1 : TEXUNIT1 : texunit 1 : 69 : 1
MAX R0.x, f[TEX0].x, c[0].z;
MIN R0.x, R0.x, f[TEX0].z;
LRP R0.x, c[0].x, R0.x, f[TEX0].x;
MAX R0.y, f[TEX0].y, c[0].w;
MIN R0.y, R0.y, f[TEX0].w;
LRP R0.y, c[0].y, R0.y, f[TEX0].y;
MAX R1.x, f[TEX1].x, c[1].z;
MIN R1.x, R1.x, f[TEX1].z;
LRP R1.x, c[1].x, R1.x, f[TEX1].x;
MAX R1.y, f[TEX1].y, c[1].w;
MIN R1.y, R1.y, f[TEX1].w;
LRP R1.y, c[1].y, R1.y, f[TEX1].y;
TEX R2, R0, texture[0], 2D;
TEX R3, R1, texture[1], 2D;
MUL R2, R2, c[2].x;
MUL R3, R3, c[3].x;
MUL R15.xy, f[WPOS], c[4].x;
FLR R15.xy, R15;
MOV R15.z, c[4].y;
SIN R16.x, R15.x;
SIN R16.y, R15.y;
SIN R16.z, R15.z;
DP3 R15.x, R16, c[5];
SIN R15.x, R15.x;
MUL R15.x, R15.x, c[5].w;
FRC R11.x, R15.x;
MOV R10, c[9].wwww;
MOV R13.x, f[COL0].w;
MOV R13.y, f[COL1].w;
MOV R13.z, f[TEX4].w;
MOV R13.w, f[TEX5].w;
MOV R14.x, f[TEX6].w;
MOV R14.y, f[TEX7].w;
MOV R14.z, f[TEX3].w;
MOV R14.w, c[9].z;
MOV R12.x, R2.w;
MOV R12.y, R3.w;
MOV R12.z, R10.w;
MOV R12.w, R11.x;
MUL R4.xyz, R2, c[10].x;
MAD R4.xyz, R2.wwww, c[10].y, R4;
MAD R4.xyz, R3, c[10].z, R4;
MAD R4.xyz, R3.wwww, c[10].w, R4;
MAD R4.xyz, f[COL0], c[11].x, R4;
MAD R4.xyz, f[COL1], c[11].y, R4;
MAD R4.xyz, f[TEX4], c[11].z, R4;
MAD R4.xyz, f[TEX5], c[11].w, R4;
MAD R4.xyz, f[TEX6], c[12].x, R4;
MAD R4.xyz, f[TEX7], c[12].y, R4;
MAD R4.xyz, f[TEX3], c[12].z, R4;
MAD R4.xyz, R10, c[12].w, R4;
MAD R4.xyz, R11.xxxx, c[13].y, R4;
ADD R4.xyz, R4, c[13].x;
DP4 R15.x, R12, c[14];
DP4 R15.y, R13, c[15];
DP4 R15.z, R14, c[16];
ADD R15.x, R15.x, R15.y;
ADD R4.w, R15.x, R15.z;
MUL R5.xyz, R2, c[17].x;
MAD R5.xyz, R2.wwww, c[17].y, R5;
MAD R5.xyz, R3, c[17].z, R5;
MAD R5.xyz, R3.wwww, c[17].w, R5;
MAD R5.xyz, f[COL0], c[18].x, R5;
MAD R5.xyz, f[COL1], c[18].y, R5;
MAD R5.xyz, f[TEX4], c[18].z, R5;
MAD R5.xyz, f[TEX5], c[18].w, R5;
MAD R5.xyz, f[TEX6], c[19].x, R5;
MAD R5.xyz, f[TEX7], c[19].y, R5;
MAD R5.xyz, f[TEX3], c[19].z, R5;
MAD R5.xyz, R10, c[19].w, R5;
MAD R5.xyz, R11.xxxx, c[20].y, R5;
ADD R5.xyz, R5, c[20].x;
DP4 R15.x, R12, c[21];
DP4 R15.y, R13, c[22];
DP4 R15.z, R14, c[23];
ADD R15.x, R15.x, R15.y;
ADD R5.w, R15.x, R15.z;
MUL R6.xyz, R2, c[24].x;
MAD R6.xyz, R2.wwww, c[24].y, R6;
MAD R6.xyz, R3, c[24].z, R6;
MAD R6.xyz, R3.wwww, c[24].w, R6;
MAD R6.xyz, f[COL0], c[25].x, R6;
MAD R6.xyz, f[COL1], c[25].y, R6;
MAD R6.xyz, f[TEX4], c[25].z, R6;
MAD R6.xyz, f[TEX5], c[25].w, R6;
MAD R6.xyz, f[TEX6], c[26].x, R6;
MAD R6.xyz, f[TEX7], c[26].y, R6;
MAD R6.xyz, f[TEX3], c[26].z, R6;
MAD R6.xyz, R10, c[26].w, R6;
MAD R6.xyz, R11.xxxx, c[27].y, R6;
ADD R6.xyz, R6, c[27].x;
DP4 R15.x, R12, c[28];
DP4 R15.y, R13, c[29];
DP4 R15.z, R14, c[30];
ADD R15.x, R15.x, R15.y;
ADD R6.w, R15.x, R15.z;
MUL R7.xyz, R2, c[31].x;
MAD R7.xyz, R2.wwww, c[31].y, R7;
MAD R7.xyz, R3, c[31].z, R7;
MAD R7.xyz, R3.wwww, c[31].w, R7;
MAD R7.xyz, f[COL0], c[32].x, R7;
MAD R7.xyz, f[COL1], c[32].y, R7;
MAD R7.xyz, f[TEX4], c[32].z, R7;
MAD R7.xyz, f[TEX5], c[32].w, R7;
MAD R7.xyz, f[TEX6], c[33].x, R7;
MAD R7.xyz, f[TEX7], c[33].y, R7;
MAD R7.xyz, f[TEX3], c[33].z, R7;
MAD R7.xyz, R10, c[33].w, R7;
MAD R7.xyz, R11.xxxx, c[34].y, R7;
ADD R7.xyz, R7, c[34].x;
DP4 R15.x, R12, c[35];
DP4 R15.y, R13, c[36];
DP4 R15.z, R14, c[37];
ADD R15.x, R15.x, R15.y;
ADD R7.w, R15.x, R15.z;
ADD R8, R4, -R5;
MAD R8, R8, R6, R7;
ADD R15, R8, c[8].x;
MUL R15, R15, c[8].z;
FRC R15, R15;
MAD R15, R15, c[8].w, -c[8].x;
LRP R10, c[66].x, R15, R8;
MOV R12.x, R2.w;
MOV R12.y, R3.w;
MOV R12.z, R10.w;
MOV R12.w, R11.x;
MUL R4.xyz, R2, c[38].x;
MAD R4.xyz, R2.wwww, c[38].y, R4;
MAD R4.xyz, R3, c[38].z, R4;
MAD R4.xyz, R3.wwww, c[38].w, R4;
MAD R4.xyz, f[COL0], c[39].x, R4;
MAD R4.xyz, f[COL1], c[39].y, R4;
MAD R4.xyz, f[TEX4], c[39].z, R4;
MAD R4.xyz, f[TEX5], c[39].w, R4;
MAD R4.xyz, f[TEX6], c[40].x, R4;
MAD R4.xyz, f[TEX7], c[40].y, R4;
MAD R4.xyz, f[TEX3], c[40].z, R4;
MAD R4.xyz, R10, c[40].w, R4;
MAD R4.xyz, R11.xxxx, c[41].y, R4;
ADD R4.xyz, R4, c[41].x;
DP4 R15.x, R12, c[42];
DP4 R15.y, R13, c[43];
DP4 R15.z, R14, c[44];
ADD R15.x, R15.x, R15.y;
ADD R4.w, R15.x, R15.z;
MUL R5.xyz, R2, c[45].x;
MAD R5.xyz, R2.wwww, c[45].y, R5;
MAD R5.xyz, R3, c[45].z, R5;
MAD R5.xyz, R3.wwww, c[45].w, R5;
MAD R5.xyz, f[COL0], c[46].x, R5;
MAD R5.xyz, f[COL1], c[46].y, R5;
MAD R5.xyz, f[TEX4], c[46].z, R5;
MAD R5.xyz, f[TEX5], c[46].w, R5;
MAD R5.xyz, f[TEX6], c[47].x, R5;
MAD R5.xyz, f[TEX7], c[47].y, R5;
MAD R5.xyz, f[TEX3], c[47].z, R5;
MAD R5.xyz, R10, c[47].w, R5;
MAD R5.xyz, R11.xxxx, c[48].y, R5;
ADD R5.xyz, R5, c[48].x;
DP4 R15.x, R12, c[49];
DP4 R15.y, R13, c[50];
DP4 R15.z, R14, c[51];
ADD R15.x, R15.x, R15.y;
ADD R5.w, R15.x, R15.z;
MUL R6.xyz, R2, c[52].x;
MAD R6.xyz, R2.wwww, c[52].y, R6;
MAD R6.xyz, R3, c[52].z, R6;
MAD R6.xyz, R3.wwww, c[52].w, R6;
MAD R6.xyz, f[COL0], c[53].x, R6;
MAD R6.xyz, f[COL1], c[53].y, R6;
MAD R6.xyz, f[TEX4], c[53].z, R6;
MAD R6.xyz, f[TEX5], c[53].w, R6;
MAD R6.xyz, f[TEX6], c[54].x, R6;
MAD R6.xyz, f[TEX7], c[54].y, R6;
MAD R6.xyz, f[TEX3], c[54].z, R6;
MAD R6.xyz, R10, c[54].w, R6;
MAD R6.xyz, R11.xxxx, c[55].y, R6;
ADD R6.xyz, R6, c[55].x;
DP4 R15.x, R12, c[56];
DP4 R15.y, R13, c[57];
DP4 R15.z, R14, c[58];
ADD R15.x, R15.x, R15.y;
ADD R6.w, R15.x, R15.z;
MUL R7.xyz, R2, c[59].x;
MAD R7.xyz, R2.wwww, c[59].y, R7;
MAD R7.xyz, R3, c[59].z, R7;
MAD R7.xyz, R3.wwww, c[59].w, R7;
MAD R7.xyz, f[COL0], c[60].x, R7;
MAD R7.xyz, f[COL1], c[60].y, R7;
MAD R7.xyz, f[TEX4], c[60].z, R7;
MAD R7.xyz, f[TEX5], c[60].w, R7;
MAD R7.xyz, f[TEX6], c[61].x, R7;
MAD R7.xyz, f[TEX7], c[61].y, R7;
MAD R7.xyz, f[TEX3], c[61].z, R7;
MAD R7.xyz, R10, c[61].w, R7;
MAD R7.xyz, R11.xxxx, c[62].y, R7;
ADD R7.xyz, R7, c[62].x;
DP4 R15.x, R12, c[63];
DP4 R15.y, R13, c[64];
DP4 R15.z, R14, c[65];
ADD R15.x, R15.x, R15.y;
ADD R7.w, R15.x, R15.z;
ADD R8, R4, -R5;
MAD R8, R8, R6, R7;
LRP R10, c[66].x, R8, R10;
ADD R15, R10, c[8].y;
MUL R15, R15, c[8].z;
FRC R15, R15;
MAD_SAT R10, R15, c[8].w, -c[8].y;
LRP R15.xyz, f[TEX2].w, f[TEX2], R10;
LRP R10.xyz, c[6].y, R15, R10;
MOV R15.w, c[9].z;
ADD R15.x, R10.w, -c[9].x;
LRP R15.x, c[6].z, R15.x, R15.w;
MOVC RC.x, R15.x;
KIL LT.x;
LRP R10.w, c[6].z, R15.w, R10.w;
ADD R15.x, R11.x, R10.w;
MOV_SAT R15.x, R15.x;
FLR R15.x, R15.x;
MUL R15.y, R10.w, R15.x;
LRP R10.w, c[6].w, R15.y, R10.w;
DP3 R15.x, R10, c[7].wwww;
MUL R15.xyz, c[67], R15.x;
LRP R15.xyz, c[67].w, R15, R10;
LRP R10.xyz, c[7].z, R15, R10;
ADD R15.x, R10.w, -c[9].y;
LRP R15.x, c[7].x, R15.x, R15.w;
MOVC RC.x, R15.x;
KIL LT.x;
ADD R15.x, R15.w, -c[7].y;
MUL R10.w, R10.w, R15.x;
LRP R10.w, c[6].x, R10.w, R15.w;
MOV o[COLR], R10;
END
