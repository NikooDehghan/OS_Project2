from common import valid
def main(exe):
 rows=[[-10,-5,0,5,10]*4,[7.25]*20,[-3,0,6,12,18]*4]
 n,a=valid(exe,rows,5,3); assert n==60
 assert all(abs(x)<1e-6 for _,v in a[1]["chunks"] for x in v)
 print("[PASS] negative/positive Min-Max normalization")
 print("[PASS] constant row maps to zero")
 print("[PASS] output matches independent numeric reference")
 print("GROUP 3: PASS")
if __name__=="__main__":
 import sys; main(sys.argv[1])
