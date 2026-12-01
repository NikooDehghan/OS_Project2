from common import valid
def main(exe):
 row=[((i*19)%10007)/10007.0 for i in range(100000)]
 row[123]=-100; row[50000]=100
 n,a=valid(exe,[row],25000,4,150)
 assert n==100000 and len(a[0]["chunks"])==4
 print("[PASS] maximum 100000-sample input row")
 print("[PASS] large IPC and worker result transfer")
 print("[PASS] four complete chunks returned before timeout")
 print("GROUP 7: PASS")
if __name__=="__main__":
 import sys; main(sys.argv[1])
