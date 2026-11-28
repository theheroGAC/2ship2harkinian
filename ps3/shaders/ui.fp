!!FP2.0
#var float4 texMix :  : c[0] : 0 : 1
#var sampler2D texUnit : TEXUNIT0 : texunit 0 : 1 : 1
TEX R0, f[TEX0], texture[0], 2D;
MAD R0, R0, c[0].x, c[0].y;
MUL o[COLR], f[COL0], R0;
END
