from common import valid
def main(exe):
 a=[float(i) for i in range(100)]; a[0]=-1e6; a[50]=1e6
 b=[float((i%17)-8) for i in range(100)]; b[25]=-1e6; b[75]=1e6
 # With 200 samples the percentile mask can mark several adjacent extremes.
 c=[float((i%31)-15) for i in range(200)]
 c[10]=-2e6; c[11]=-1e6; c[150]=1e6; c[151]=2e6
 n,_=valid(exe,[a,b,c],25,2); assert n==400
 print("[PASS] nearest healthy-neighbor correction")
 print("[PASS] chunk-edge and consecutive outlier cases vs independent reference")
 print("GROUP 5: PASS")
if __name__=="__main__":
 import sys; main(sys.argv[1])
