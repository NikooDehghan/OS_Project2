from common import valid
def main(exe):
 w=10; lengths=[9,10,11,19,20,21,29,30,31]
 rows=[[float(i+1) for i in range(n)] for n in lengths]
 n,a=valid(exe,rows,w,2)
 counts=[x//w for x in lengths]
 assert [r["decl"] for r in a]==counts
 assert n==sum(counts)*w
 print("[PASS] W-1, W, W+1 and 2W-1, 2W, 2W+1 boundaries")
 print("[PASS] incomplete tails excluded; zero complete windows handled")
 print("GROUP 4: PASS")
if __name__=="__main__":
 import sys; main(sys.argv[1])
