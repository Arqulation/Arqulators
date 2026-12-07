#!/usr/bin/env python3
"""The ark-and-lightning logo as a trace of the source art, which make_logo.py redraws.

The picture is a trace of the source art at its own size, 1254 x 1254. Every shape is
stored as runs of pixels, and every shape is filled with one flat colour or one
smooth shade, so the output has hard edges and no compression noise.

    python3 logo_trace.py                 writes logo_trace.png, 1254 x 1254
    python3 logo_trace.py -s 2 -o big.png each pixel drawn 2 x 2

It needs only Python 3 and its standard library.
"""
import argparse
import base64
import struct
import zlib

SIZE = 1254

# Flat colours, most used first. A shape's paint number below 27 is an index into this list.
FLAT = [
    0x070226,  #  0: 59.24% of the picture
    0x03F6FC,  #  1: 10.22% of the picture
    0xFDE422,  #  2:  4.93% of the picture
    0x030651,  #  3:  3.67% of the picture
    0x060246,  #  4:  1.45% of the picture
    0xFB4D75,  #  5:  0.95% of the picture
    0x0B0352,  #  6:  0.82% of the picture
    0xFB586D,  #  7:  0.79% of the picture
    0xDD0EBA,  #  8:  0.49% of the picture
    0xA803DE,  #  9:  0.42% of the picture
    0x02D4FC,  # 10:  0.33% of the picture
    0xB806CD,  # 11:  0.33% of the picture
    0xA203DE,  # 12:  0.28% of the picture
    0x02E8FD,  # 13:  0.22% of the picture
    0x4F02A8,  # 14:  0.21% of the picture
    0xCC0584,  # 15:  0.17% of the picture
    0x0A024D,  # 16:  0.16% of the picture
    0x050535,  # 17:  0.13% of the picture
    0x0C0257,  # 18:  0.08% of the picture
    0xE2106C,  # 19:  0.05% of the picture
    0xE6156B,  # 20:  0.05% of the picture
    0xFCD51B,  # 21:  0.04% of the picture
    0x10015A,  # 22:  0.04% of the picture
    0x1E0169,  # 23:  0.04% of the picture
    0x05042F,  # 24:  0.03% of the picture
    0xB903C2,  # 25:  0.03% of the picture
    0x9C02D5,  # 26:  0.01% of the picture
]

# Shaded shapes, paint numbers 27 and up. Each is (cx, cy, half, red, green, blue). A channel's
# six numbers c give its value at pixel (x, y) as
#     c[0] + c[1]*u + c[2]*v + c[3]*u*u + c[4]*u*v + c[5]*v*v
# with u = (x - cx) / half and v = (y - cy) / half.
SHADED = [
    # 27: x 539-1103, y 509-583
    (821, 546, 282,
     (251.12, -0.1, 6.69, 0, 0, 0),
     (66.14, 0, 176.84, 0, 0, 0),
     (107.19, 1.18, -103.99, 0, 0, 0)),
    # 28: x 611-1062, y 424-495
    (836.5, 459.5, 225.5,
     (232.65, -1.66, 118.51, 0, 0, 0),
     (13.38, -1.15, 37.18, 0, 0, 0),
     (150.81, 1.59, -85.1, 0, 0, 0)),
    # 29: x 208-1003, y 737-991
    (605.5, 864, 397.5,
     (251.71, -1.2, -15.14, -0.11, -6.62, -48.62),
     (200.43, 10.66, -220.29, -3.69, 59.65, -364.76),
     (40.37, 2.62, 92.74, 0.34, 26.18, 272.26)),
    # 30: x 138-491, y 509-583
    (314.5, 546, 176.5,
     (251.49, 0.31, 2.35, 0, 0, 0),
     (68.01, 0.34, 110.29, 0, 0, 0),
     (105.49, 0.2, -65.54, 0, 0, 0)),
    # 31: x 178-542, y 424-495
    (360, 459.5, 182,
     (233.03, -0.06, 93.92, 0, 0, 0),
     (13.83, -0.75, 31.82, 0, 0, 0),
     (149.83, -0.2, -68.61, 0, 0, 0)),
    # 32: x 848-1123, y 597-674
    (985.5, 635.5, 137.5,
     (251.77, 0.08, 2.34, 0, 0, 0),
     (112.29, 0.34, 41.19, 0, 0, 0),
     (82.49, 0.78, -18.75, 0, 0, 0)),
    # 33: x 285-921, y 830-882
    (603, 856, 318,
     (253.15, 2.51, 21.59, -5.59, -99.42, -786.52),
     (151.94, 62.21, -8.11, -46.65, 68.67, -559.95),
     (35.22, -25.06, 23.62, 26.01, 36.46, 1133.53)),
    # 34: x 116-386, y 597-674
    (251, 635.5, 135,
     (251.87, -0.13, 2.1, 0, 0, 0),
     (113.72, -0.34, 35.56, 0, 0, 0),
     (82.02, 0.13, -14.46, 0, 0, 0)),
    # 35: x 343-896, y 880-931
    (619.5, 905.5, 276.5,
     (251.92, 7.47, 21.8, -9.53, -45.61, -344.85),
     (102.51, 62.34, -75.65, -36.71, 57.23, -1144.83),
     (61.89, -28.98, 59.85, 20.57, -2.74, 206.2)),
    # 36: x 690-843, y 623-761
    (766.5, 692, 76.5,
     (252.27, 0.24, 0.96, 0, 0, 0),
     (167.88, 1.27, 25.49, 0, 0, 0),
     (30.32, -0.68, -4.35, 0, 0, 0)),
    # 37: x 522-864, y 942-981
    (693, 961.5, 171,
     (242.2, 21.09, -42.48, -16.39, 54.83, -367.46),
     (31.53, 13.99, -51.5, -13.09, -4.21, -262.42),
     (103.75, -13.45, 24.46, 7.58, -34.71, -73.78)),
    # 38: x 880-985, y 813-1016
    (932.5, 914.5, 101.5,
     (251.79, 8.8, 2.72, -38.68, -36.36, -9.24),
     (187.89, 6.36, -63.48, -40.17, -30.03, -39.89),
     (33.47, 12.73, 27.02, -24.1, -51.38, 5.78)),
    # 39: x 346-366, y 712-803
    (356, 757.5, 45.5,
     (252.6, -1.76, 1.34, -178.29, -1.26, -1.17),
     (176.26, 0.41, 23.96, -12.84, 0.73, -27.75),
     (30.98, 7.57, -1.83, 124.51, -9.97, 7.01)),
    # 40: x 190-257, y 954-989
    (223.5, 971.5, 33.5,
     (40.84, -0.1, -42.48, -3.59, 6.72, -76.11),
     (5.56, -1.77, 14.59, -1.08, -8.72, 17.14),
     (124.4, -2.42, -72.37, -8.05, 10.39, -136.63)),
    # 41: x 529-922, y 830-870
    (725.5, 850, 196.5,
     (247.77, -3.26, -81.38, 0, 0, 0),
     (169.48, 0.62, -230.89, 0, 0, 0),
     (51.13, -6.83, -314.51, 0, 0, 0)),
    # 42: x 715-755, y 1163-1182
    (735, 1172.5, 20,
     (1.75, 5.08, 3.97, 0, 0, 0),
     (4.04, 0.77, 0.73, 0, 0, 0),
     (74.93, -24.36, -42.28, 0, 0, 0)),
    # 43: x 491-513, y 1167-1183
    (502, 1175, 11,
     (6.94, -2.76, 3.3, 0, 0, 0),
     (4.37, -2.12, 0.22, 0, 0, 0),
     (60.12, -9.68, -24.09, 0, 0, 0)),
    # 44: x 876-896, y 999-1019
    (886, 1009, 10,
     (247.44, -0.58, 2.05, 0, 0, 0),
     (85.87, -15.1, 1.91, 0, 0, 0),
     (71.03, -11.82, 9.84, 0, 0, 0)),
    # 45: x 510-527, y 955-974
    (518.5, 964.5, 9.5,
     (171.9, -0.29, 15.9, 0, 0, 0),
     (2.36, 3.65, -7.36, 0, 0, 0),
     (123.49, -4.11, 12.68, 0, 0, 0)),
    # 46: x 689-707, y 412-424
    (698, 418, 9,
     (29.3, -2.82, 5.83, 0, 0, 0),
     (1.99, -0.81, -6.22, 0, 0, 0),
     (101.51, -16.41, -8.97, 0, 0, 0)),
    # 47: x 414-430, y 1149-1158
    (422, 1153.5, 8,
     (8.25, 3.96, 14.09, -13.76, -6.51, 15.63),
     (3.17, -0.3, 13.48, 2.46, 4.15, 33.36),
     (41.48, 22.3, -19.07, 9.31, -5.57, 80.01)),
    # 48: x 377-392, y 1133-1141
    (384.5, 1137, 7.5,
     (4.94, 0.9, 3.88, 0, 0, 0),
     (6.64, -6.47, 22.51, 0, 0, 0),
     (47.3, 8.63, 20.92, 0, 0, 0)),
]

# The shapes. Each row of the picture is a list of runs (length, paint number); rows that
# repeat are stored once with a count. The numbers are packed 7 bits to a byte, deflated,
# and written in base 85.
SHAPES = """
c-ozud6*l;mB8PtYH4(gMruiOYBU-hqZw%~pBNwb!uY}%<J;VqZ43!EIS8=30o&YQAP3<HHv~vHl0YDQUjP$M10mtaw}g;DA
U6rSn=EV~WXZl)-D-
8WTGFt8cs%`nzgJaVT~%E@pVR~RyC9&vNrT%F>8F%8YH)}8HNd~#iAX<Do}<AZ5I>d>l5b16MIikY@?i;o7Wk+H^wF=M!_UF
F$cHU_crsptu+5_C@ML_15AT+679Wy*D<9t=;R3|3BkWdz77nb&^8~Ck`1KOj@Zq6&3m;x2VJjbQ!Aq>e^95|?LmwY5z!wGm
Q1n6x3vGuV2r9XH_%}f%TZb)`!-Ys)fxGR-
q4>YTI9!SE2$*FZ&ct&h{iq!7k2`A)XW>8Su;ncQAq*3w&>{FoHs0dmDu=>2{IY~OeCXrD1Gop~Sh6}i0RO<n{Yt=G?uIkOE
SQeJ;Lyv0+$%XWn?kP(&^WXoe%%&ATWAhUGeR#3nBfQsN9Z7Yj;+T8EOmwU3Rva{`8hNlzs;e;V3K87q1m|C9h!rWnxSd<9S
*G~s}d^UV;njTMmVIkJSbq)2ptc@hV_7eu{xpS#F<q5JskQbUo|sy0N%}^J2~`2TS#(f1b@Pzi;yb1o2yi@?+Q5EiebyOoLU
>3iT9bY*?5C9b}>@M4ctQ%E8*iDqe(Dqc-IIhyJMH|_^HHZ;uU6W20p>DYmq3$0vsFWHlHnSM{23^{=v0XVl#2K8Jo#t`2_K
}JvNMQaO?>#&lP(Ksa3mqI8<XVBekAmK^40JX>Ocmi%TPZJ;EwS9D^Tm>pbG`a%*nj_zpNx{1j<qypIs(cnR<2_-
fdN;#Yh~0E2HKjN|tZj>Uxx{u5yU-!VY}_u4@b|A-*N3Ven8WICjsP<X-
r;vxxR4cv+1FD9%lc8j=FR1$y1mdW~XfrI^&*^LGp#VN$DX7)>j7G?#!$%~=EsHf)CW0xYWAobZHID;;MH!I*7kW}ne0V(_i
v*!@<c$J;q#(6X>M8wJ3Y4H|UBP_<n)U7Wf1YAOrmV1YQk!P7T684&1F<=VY#Qn?<qrlT9&*7Jlma{V<PEBy}aFtUb_26{8*
$p)d=JEdenN_$1SJgrqpeKp%A}x>=7<rWARd_kVWGvI@I1mQ$2^Q|-
k?jyB;V=m+DDo)x`hDCb*VPJ#LO%;=6IA2eg7g$dX!P1k$n!L9EYOIV)=Zd$-?s_FGznZn9-sWALYYq-
^?MM84B?vyZ6W}tR;2?$qZ@cXi!yRI(#c=N;vER*W2Hkzs7o^*#wp@kE&)9R9hWy2Vt8;(6<_0y_Y^R4Cy$y%aJs?I<sobEG
M^ttXozNTWes0XXIbHViS2v^^~46svh&UOki|FClrg#V=6RZliu=6y7HaY0O8GZ&`%L}<ik!v!@lNJfG2dwLAEU^c{1Ey_%b
>=*4>x)6JTG@>@Qt+P^X3V~mr!p_p{2`k^0bB1X(WW9h3+fvvX)R}AtX%qM@YXm5?(;+t(6pND6FH(mGCt_T@PVB^jJb4E^Q
#}LCC5KS)i@)pDZE8bJN#A$nsEZR6>r2qHG`(@T*n{b74xYpl)m!bqlYc2tf<q!Fgz@J0pfK=Ak{G#GL|OM)5m_$I#(r40kb
HN~2^~1ttjQcxFdD;4&;3P-SLl4me<$imkv78jb^YI1Re+5{74~1$T0lEyt-
;&TeLBQlSUZ{NG(+o3P+ydEQ^uWgjE_2F33YHddH)v6}@|Z!(`38=#Q8%wMCpr5<}0#lsGE1{FS=CcnipRNoMuMQA(yzKA;M
B4MIY?5EI~7V5>znxRK{H*6r`LeC1S+MRW|fPD_+w-7x!ZSYD;@iS2)@*I<lNlvBTd*MKfOvW~oY^Kvr({1VsCa-
f&lKy=L!bCDybdXNEfqh2hSY*BUg^lP;Iw6QY+A?g0Q}8j`<O_NVYoR4(pkhT%po};Tx6SY=-
igi@Z}Kj_hdTWfMZ2+^o}#umXfKs~3ax_2)9ml2t4hPP7W<s|R-
~5Ou!z=TTAJtM(X@Xy6pU^nTt`Whax!51Cb};DbUuE%Ma997N4U&kOn{G;*<LzB5jE^JHP#?4EOuip9uAiyp5vwHRYk{T{^_
2UU$0hG-
@*x%h5AOiSpBe$?kI7WbrcO5(~7R9p32b$55V16)sBJ71t|k~Bwf$dv>a`Lv%IOkny$#HReFF3gI}Bk$6&kvT*U1(nvbL&a#
^#)zrv9?<UfsulUq2ArhuDQt6AgM>5?t7IXm#PMj5e+bGW~s&T=BgO!03H13ipoa0NC|mco}BE3?EBw{jT$-
$YqTx0k9?f^~LffF2m@DkcB+iqgT#b{ft>8ZCamkM=S)cNK>G`(e4NQ;B(`{p0uS)<HD;_o83o#b{X3rF4Sy9P=>xyWG|u(}
|eQ)9C-g1o%?As1xFs@fOpYhu|^vQ>e${v`cuV$^-
Ctl_!{A$@dS%M<6(sgb=nul)5T{QFs#lSJ}&=ieEI`L5PkW1y7;>Yu>yFG2%Z$|K%?J68cZK_>a}ORyiHKivH6~ek2!msh!i
o&zP^J`s?u5(7%It5p*Yy+WBk|1)mspJB~8;7YkJzt6V5fi|WtqoKENxdp;e!j{fb6C&mu9^A6^;t9~0Z0a%&oCT9lp^lD=g
7W76y>-E7C*c<Ridv_Tbf$$QV2((%}A~IcMPlMM)?-z~22=(AjCpw$P#S%huDC-g@x)3R5V-E{ee=VZ{evinMJQ-
E@puy7cf#^NQV4(_oKxE3qdf`Kh8F^>J_eDmB!$ce|k-cZw$mijQOjZdU_EbpNPNvha+~b)uoi5;Ibw~!TwUZt^-
9dKp?v&9~LZ5{fD(DW``+2%`&!f!?KVi5@5AA}{NpyIi4vE2o6%sVb4@4&KBtntR@N9)VDSNjXrA2HcFEnVS&a<fBp4USiQO
&E87>wG9tdb~<dFAZm91pS;o)Vf)WCWg&nv*;!w78k$AX_+xNg1A!+G(`SsMhneK}zt9)OHvoQlj-
)qxE^ai+1C5${V7Rcfd17D@@WudwmxvGuf_)Fv&il#hk>**-rhSND1~ib8N&_&vq`&-
GU*5NG;iSh8FDW)S`X6Q0peE8zLzQ2`!LXu4$<gwNUCa8m6%3Uu)_ptu5sPncA$1l&Z25=%o7ksF)bMD^n*Z;xoz9qA%klVL
R!h<<TOjTO<mDM9x8KRUj3CKC1IRVQT&eYwO_^LyNPvk!E{pgTetP)?uduqlx#4zMcx+0(UYVpnD@mi?rEV508nyTm^?<C9T
4Duu{Y!+W+*?;<X<3ioSdu1xd-%6Q@%-gt~#0<ER2d>A_<SrD&W**s1vKicbBpFtw~fA-WiVMasy-l_GVlGFp_enx?ukbl9k
j0^A}}tCb<DMhps6`X;x5x`&Y@qrHK}HHBae8Ka`LYPC6Q`)sX&-
bRM@u@xi1#wL(`|3FRaTSKFW)^I}`17GTW)O@Kmw!${SZlSHA=6(T=rsgjY<M1(Rc4IAEBD7Uxl;JK^${3s@G-
r$UG*EPxvO^q9&B{X1ZV9)wU970JjI!3i#T;;2qp;I$T`07*&8-
WBwvMb4wd<2uS<%kzTGQCdiKNZyWQ!g=HQGY?wZ#yru?rM?5<$~WH8R>A8FwO$t#W-
`s%9*w*5^)ineEiJ{)26e^|12PSj!T2%ic(bWn6z{b;3s|W<iORA)4^s%C#uIj>;*CwkFOP^fq#?MJP|e=@#>vI$dJE)6r_%
)2W;+yoaVEP3IlVjZM_C>asb)%UJ*^yMr$00)%0)hDNHl(+S@-
owd+M53*H9UDP@70XwtA$E?Jmy)X(H5u&s0pKGkHcC9GBET|Xr(BamEseOpKj!&d@(ZH?IDsB5a=GrHq{S0$6+*$#Ck1p+1%
<b>i2H<y%wa&swU2O*4wCZWHsuievKSCI9Qd*v_&(*@z=0e1-`D(Nb?dEH=U{z~}5ku>TxrJdmpVq1-
oZ3|a`n|MD+aAYUnY4c*Jqk3_hQ&DoCW#@KSC~n2U<jV`)S}`#L8VNF1*CN})5hV5Lbk5fO|4g24z?Bgotoc6%fiV@E74<er
L=fGO&7lQ35l&D*REGZ(Ll_%$804gS)2{`peA!86}2BuDNKPhiL(EPbf0#d^=$YKYBg$<&RVly-
`Q{<YUKtRHqf|*4s90Pk6MXtb#=9<rRnfHA*R<?zK66Ow<%G09<>8(E1+tVUPm!XnM3PZT}9MYs(n;fc^b8awu)xc8Tn%FGi
sUJP~nQ|D1&fjGo=U@V<Fer>7cd0xig7Yh>^m|suHMC#tZYDiWaeyOJyxa4}7StM<TrKpInQl!k~!<a8fOv0z-
UNJg}<Uz=3Fq>Q;C<BnO`mrjm#ESxNDuB`MuT{dE<+o-
*2U3~Xy+<zUQa3DbHNeY(>cZ8_GmLY)q)M62l_{Trs8_<^1YqIp6dMr;Y#J)wjsEJ(+!B;Q1n7N(<CQlxp)j&>wqr*Y9fQNj
QYOeA5Do+CM7DkV-ZA%*j)x292(nj~b>VdyfGdT;@V=1EaFCY^?Mds2Jdq(5V=-
O2VK92`3q%AIu+VsK(?SS84bB~T49qXwzF6aFk~Buz;}u)J1^!AYisHPW9X9P5_a-O|khR-
`vVAl(bcyJQ(R<b%V<K)IXcn*`h?OlxyMx@!&}YkD^dxLcSfu{BUKtVG3%!F<Y}n7M%Bmico`Z+DnlJ@Yk8?@;EJK-svGy4_
q}$HGpx^=U{_@5Is}=p^q=cY>@b_5`?6HmrLYw0lY1iM?2?CuL|6Ur5!>BRO4P>cJH*$!OCnn7&UqEKF9dh3PE#(mBx5y0;s
xx}E7RxLvvppUp_p<-
D!NkhRABf_}5r5_1~2%JeM);zhgTb2;x|`gI9<vAsb#hLb2J>YP#4Nfxt~p+&t*$vMi%Vuz>EPM3>}$TBkfV4gDG_9?h2kfq
=TkP2pDjva0c<P=2R4*x^azBMaBmPW|ZVOzzDxvZziayi27JdIi5cA_q4A7-6~&t1whT*|PsHSy(iBQl)!^b-
;S*({gj_Ow{lE2Vb}xL($lMNSX)*KxYlUnw!V9CFxIb#9PWs|`aaqZ?+|HKb|G2}kP~*uh2$TKtp4!tb=`X}})|NdL4z2mNp
Q`WiaB6wLA$sHe!iQDn8!znK2X{%)ej(Gtg22B!N54C{T&`bvdtsC2q%Zu9p*7anh#Ihdl%T>{?2Y`D~(?I?Y|p;>?zWmYfw
vqPm*n~U+1mMxb)?G`(0L{aiVSjh)wL(uO|h#3h})yWs&1xe@rGgKXVlIe)pTKd20JTJ3;w}a&H5b<{6&~G|fx^xxiIhk##I
9tid+MH?re0?WrI5YhH$~jkL1Em?{olXBMH%4y4aI@_8K(00Hm#uy?gRY3b6v(EjThb-2;Zt-
i+p5{ZzdY#ohl4Ht4x^OL4bVrWEN+ce^4FI(Q%~_(hUn^=c}E9*e*QSj7P@WoCoLQq>nOuV8L83>2z^D`=_tDwx0-
f0EUC47O3xq+C|gipvn``e`yI^QEul!xvB8uwe07aug1ttKQD^%+j6{v`F2afV0A%x1OfyBsR`XLOZgUS>S_jQXLn~mSzLuo
vcoLl*f1IbHeI%Vm3U^T3y^I0s|HcO2EGmXqEmP?lX6YKXn`Q7vmL_VH)Bi;HZ_&{B7~ws;(SxTcqo4Y2{~BXeFhgUmVx(Y(
htWsIXXspN4dZMNB_qRs@g{?3L4Cv5(CEX@(&e)o`$Jn&z_&Ejlo$=Xiu5U34l2?l2qa=jQ;NcIBz5t})AUb6r;>`)vn+KcZ
>>rx>X@^X)Q`F)1ry!Ln>5uXmO7}_UQ%!JQY}AO4VU^-U-
DutKM4jKNP$E)c>$NySjr{OZ!YDN=QWp#$z9E)U}7lwPuWx|C;zvZq*I&z(M)QmF8F(MsgV4emo$iB8q@_Pby9WzQ<dU0&q+
#rUTwxExB4K^qnlzec{k=i5XxK|>^47TnmAp38gY7SMeL>$eTh3Qbxp9Rp4y|-J0_y0>5Tn}Z%jnZBr?fx;--
nHIU1A|HAy?h25LUhlZ+;=udnXc+G47OL|3vsakYo4yVWBTdzxvbbP7&LoZn0<lXkpI%kal{u#G>L+fKv6ue6UelXugya6WV
X?6C*$qVNS(zJIIllknB5d~cp8=4-
jFeotOG&05YMG4kZScoBahTz&AmAGFr74ok?vA#q8!(+>XZ97d=++pz#Hfu{`PDB*s(XB+r30r!f5dF1rKx_FXiO4UihNJpG
5S=G_u=o)9VV-OOiGpg>6N5wmuI!DC23`f*+qHtuzsZ&m|*j9B!RDGDe$HUnWPn+fF4(AX!nYQJ%ns95U;QDH-s-?A?TA-tK
Nbk^wG)rFx->%h@yHVZPM90Wb(G+vgI;z3Tm0nrjmZtN(g5>z6e8ve_IHa3u79yknUKQKva$dut`ig+=5L-
uIt&04C><NhLs6@LMg99fjE*gq?iye+OdWt+Y8;j;yPgso8d}%C3M}Jx)O0TnyjlSYtVh*FGxB@<97jx>$7~PY+5^2&#lvqs
X;j4&gkfVnWgy7FOFs|$sRO}#su><4k)1D5ykL-
;Dw+m%1Z{sEEHX5CV*`_XJLlbo}kH>)B6Qi4Iy@c|D)J5!#;cPivN7dq<>JhbNHWfRmKb_(LZPu&eR|OQ5n56EmihMRzF$41
l?qx9!o7!U3l`O_?LD+!4p*(b0;vPwouBJnpzwv5H+E58}x5Oj77r*V2x?mPbGx$pom1&?PX-Hydn50gaP0}p<SU4rLOC2z$
D(SG+l9KhLB($|j=xOso){@(mJZe*qhNJOueu(RYV4EL0+Jew;=?R;j$F)_xP#hyY1{q7$mAaO?eVwW0VMlbF%%#xR7KWl_Z
Nr70R&QIRV%=qYSJ-VOikqOFE=C`Jfw8U?FCK2Q5_j=8l5#Sm%!Trhx@Nm&4#P~GFALZOiH3F`=IhvF)K<IQ>9FU?0f*fWaz
sMPo*_G$X7o8~XzXXeH<EVvT@&!T;Q-X?<dkuxEvEn{MT-
y~=`41^T*`^J@n0Gq;&$E7dk=d~H^f!Wey}P!V&#m|Q`e)WpT({QeyBJ=evYiYrk}%3mwymkinPRXLhDFSC1go!l&}YBhxGq
Q7^Q^3CrgNov^WxyDq%>TKynA34O4Mcj(WS&?M}u?a>R7oM*I!SwY%{VVRuEMftwt$mm1y6^CaUkuSe3Ne2&lZcJeWH`s7mF
W^*V=m*qMB!gLKEr!%&=^yYi{FEY%rNj^pu56Yty-wMkrynscyP&L6znaj(MrKnoYL*j$9m$UIfxxmSXX!BOfW#oB;vrIgO%
d2=AzRI0YgYV@pl9(8y4m_P!7+P<+pZ9YpoAHa5lBcbjsZ5teOF0qGZlvg*$|6|Ek5(SmJXqwihG_vbti<#D-i@-
9^x)yC4&Y*%7;kWaFZ0<xgw(qYG);en`|Jgz3Wgh%R?!BrY-({@tSZ_(O0Q@o+*j2)vCpQ>rMS{wL-le1rH$diG(tupW@*#q
IKIi+8@%CepcVK97``UjG}8XWm#U(jZ7Jih30r7As3_q#cy%P@i%L0#_h)t4E~MVEvo}y~G1*SUB{nvSFMG2$nZ1N^Gp?wx8
8rBqMc(BJL~J8&lKjoOA{J<?GlMSs-
%Q+(FWT{d+|Plt_>($V)Ww7Nftj7dAJ@Us!W;1LM%e~lM2lN3rn=YH#iRISEiU4RylMM@vrm)rBR<&{S&S#ksdVcyoD%*1cY
a|1kewZJbz}+gX*k{D>b))&Ulmzqa-Ns9{Lsj9nvofkAA&mVN0~=I<hLGdC%zO#q-
w0hn9Uf&6UkVD(lYj=GGbK6xdLRxSV?76jU(v##AH8zvlyd)=Z<J-?B+KGv9ScThQ_+c{3gcw$UK*!(JjSpY>MoMA!SU1ab-
wa^x24*#?g@+c9TIf!;Zry{#-<2u7Woz6x_{UxsJ-;Vr_gX-93JTk)0^dK|G3v!{rS2@N0yE^7zO#LaxHEpj5973I-
`_s5Xv)%lM1iTaD<KkxofPujB8Io6+4UjaM0kuH$xU5e+xF2>X+9t!H#i<XRyQ#d9lBzZrd38Ubkpw8#%MImQ9OfhlxJD*;u
|R2oUYN4X~SSCqz!nnKsJCL#%`=`>r`GBMuj6rvwFB5~QGzhIKGdc%}KWF#g-
bVDKX7w!lqVIq0Tkurj<`m+uexQE|M<sFUa`|MG{(P`M`jG`m@TcmZWCi*tgV}y#{%Tcp7iq7QsQ(@p?LCZ)rI?gZA(gKfgG
^9UgM#u1Zc2zWNxz*?(xhncgq_u#f;eFiu;YpXHoD!NL6QR8*gZd(aJu6@mwobatU_+rhQHJ#c@MSM{2g+96cypM+B9r!1*z
MHi4%Rm5(z+}<>5^I|3>KSou}5C(b4HmGFLcl;_)EU#ukc&B&UcVeeA^_m@jM%8)yJ4<K|3jhZa~^naYpb>L37(4pO3%hmcP
aGG$8}y+vL;=8pro|^1sFJUlTGiK24q&S|$$+t)Wg#5`CXf>n(m^8?%L>?Q(wTP#Mz~FhPSv$ESFb15h8I+?1@8x<Q1StdI#
ar}aI4$yjteOuKI{wusiLWS4GZBY3f-x`-Wwon0}D#Hm}EgcRxOikjpgxmd+pRXo!bFypgmdTJ(XQ#Iwge2UEr^-
8VWLjzHoJfiqemqAm~M>M1hlZGt%49b>rH(g;9TqtQ|40SDF5GZ%aHWP#iOvb5QZNt9MA5n(N9Twu8gRrkFIZP8ZR!$N)NWB
S=!D37k_zg<EoRCp{GTvAV;&eUifQ$OI1BieE*)E+yth`p)!HXm;!B|%u+w9?%>m{tC(A!*uGxQe9xDgUYC_4Nm%7nv;4*wK
oUwICG-wMTsX<w8zLZT9)Wnsv)LJ#o!1Y^V3A}y^x*{=KLb_SY{z-
f35>N}Ljhdc0E)VJe9_QUn~5*6%wP{MZW5Pd(Eu)#X?NjiK+C{g}I!Z!r|RYE}0k6r3l<X>MwyqVuWd6Nd;P`~;m{kTp2THv
=-{vQCkb>a
"""

def rows():
    """Yield (repeat, [(length, paint), ...]) for each stored row, top to bottom."""
    data = zlib.decompress(base64.b85decode("".join(SHAPES.split())))
    pos = 0

    def number():
        nonlocal pos
        value = shift = 0
        while True:
            byte = data[pos]
            pos += 1
            value |= (byte & 127) << shift
            if byte < 128:
                return value
            shift += 7

    while pos < len(data):
        repeat = number()
        yield repeat, [(number(), number()) for _ in range(number())]


def shade(shape, x, y):
    """The three colour bytes of a shaded shape at pixel (x, y)."""
    cx, cy, half, *channels = shape
    u = (x - cx) / half
    v = (y - cy) / half
    out = bytearray()
    for c in channels:
        value = c[0] + c[1] * u + c[2] * v + c[3] * u * u + c[4] * u * v + c[5] * v * v
        out.append(0 if value < 0 else 255 if value > 255 else int(value + 0.5))
    return out


def render(scale=1):
    """Return the picture as a list of rows of RGB bytes, each pixel drawn scale x scale."""
    flat = [bytes(((c >> 16) & 255, (c >> 8) & 255, c & 255)) for c in FLAT]
    picture = []
    y = 0
    for repeat, runs in rows():
        fixed = None
        for _ in range(repeat):
            if fixed is None:
                line = bytearray()
                x = 0
                any_shaded = False
                for length, paint in runs:
                    if paint < len(flat):
                        line += flat[paint] * (length * scale)
                    else:
                        any_shaded = True
                        shape = SHADED[paint - len(flat)]
                        for px in range(x, x + length):
                            line += bytes(shade(shape, px, y)) * scale
                    x += length
                assert x == SIZE, "row %d is %d pixels wide" % (y, x)
                line = bytes(line)
                if not any_shaded:
                    fixed = line        # a row of flat colours only: its repeats are identical
            else:
                line = fixed
            picture.extend([line] * scale)
            y += 1
    assert y == SIZE, "picture is %d rows tall" % y
    return picture


def write_png(path, picture):
    """Write rows of RGB bytes as an 8-bit truecolour PNG."""
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    width = len(picture[0]) // 3
    pixels = b"".join(b"\x00" + line for line in picture)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", width, len(picture), 8, 2, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(pixels, 9)))
        f.write(chunk(b"IEND", b""))


def main():
    parser = argparse.ArgumentParser(description="Draw the trace of the logo's source art as a PNG.")
    parser.add_argument("-o", "--out", default="logo_trace.png", help="file to write (default: logo_trace.png)")
    parser.add_argument("-s", "--scale", type=int, default=1,
                        help="draw each pixel this many times across and down (default: 1)")
    args = parser.parse_args()
    if args.scale < 1:
        parser.error("--scale must be 1 or more")
    picture = render(args.scale)
    write_png(args.out, picture)
    print("%s: %d x %d" % (args.out, SIZE * args.scale, SIZE * args.scale))


if __name__ == "__main__":
    main()
