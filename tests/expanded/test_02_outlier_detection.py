from common import valid
def main(exe):
 a=[float(i) for i in range(100)]; a[3]=-10000; a[96]=10000
 b=[2.0]*100; b[0]=-5; b[-1]=9
 n,_=valid(exe,[a,b],20,2)
 assert n==200
 print("[PASS] lower/upper percentile outliers and strict threshold")
 print("[PASS] duplicate values and tied percentile thresholds")
 print("GROUP 2: PASS")
if __name__=="__main__":
 import sys; main(sys.argv[1])
