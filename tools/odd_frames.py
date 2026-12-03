# usage: python -I tools/odd_frames.py build/frames  -> pictures that differ from both neighbours
# Persona flips each picture twice, so repeats are collapsed first; a one-picture glitch then
# shows as a picture far from both neighbours while the neighbours are close to each other.
import pathlib,sys
fs=sorted(pathlib.Path(sys.argv[1]).glob('f*.ppm'))
def diff(a,b):  # fraction of sampled pixels that differ by > 48 in any channel
    n=bad=0
    for i in range(0,len(a),3*7):
        n+=1
        if max(abs(a[i]-b[i]),abs(a[i+1]-b[i+1]),abs(a[i+2]-b[i+2]))>48: bad+=1
    return bad/n
pics=[]  # (name, pixels), repeats dropped
for f in fs:
    px=f.read_bytes().split(b'\n',3)[3]
    if not pics or px!=pics[-1][1]: pics.append((f.name,px))
for i in range(1,len(pics)-1):
    p,c,nx=diff(pics[i-1][1],pics[i][1]),diff(pics[i][1],pics[i+1][1]),diff(pics[i-1][1],pics[i+1][1])
    if p>0.01 and c>0.01 and nx<min(p,c)/3: print(pics[i][0], f'prev {p:.3f} next {c:.3f} prev-vs-next {nx:.3f}')
print(len(fs),'frames,',len(pics),'distinct pictures')
