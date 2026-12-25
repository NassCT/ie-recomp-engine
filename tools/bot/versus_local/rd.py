# rd.py RUN who:addr:len ... : words
import sys,subprocess
run=sys.argv[1]
for x in sys.argv[2:]:
    w,a,n=x.split(':'); a=int(a,16); n=int(n,16)
    o=subprocess.run(['./p.sh',run,f'{w} r {a:x} {n}'],capture_output=True,text=True).stdout.split('\n')[0]
    h=bytes.fromhex(o.split(':')[1].strip()); print(w,hex(a))
    for i in range(0,len(h),16): print(f'  +{i:03x}',*[h[j:j+4][::-1].hex() for j in range(i,min(i+16,len(h)),4)])
