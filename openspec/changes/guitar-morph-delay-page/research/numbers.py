import math
k=2.5;S=math.sinh(k);fs=48000
inv=lambda b:0.5*(1+math.asinh(b*S)/k)
for st in [1,2,3,5,7,12,19,24]: print(f"PTCH {st:+d} st: x={inv(st/24):.4f}; {-st:+d} st: x={inv(-st/24):.4f}")
for x in [0.25,0.75]: print("PTCH x",x,"->",round(24*math.sinh(k*(2*x-1))/S,4),"st")
print("TIME default x",math.log(350)/math.log(5000))
print("FDBK unity x",1-math.sqrt(1-1/1.1),"gain0.35 x",1-math.sqrt(1-0.35/1.1))
print("conv max age",5*1.75+0.005,"s =",(5*1.75+0.005)*fs,"samples; gran max",5+3+0.75*0.5,"s; 2^19 =",2**19/fs,"s")
d=[142,107,379,277];t=sum(d)
for x in d: n=x/t*5*fs; print("allpass",x,round(n),"->",2**math.ceil(math.log2(n)))
print("DC R",1-2*math.pi*10/fs)
