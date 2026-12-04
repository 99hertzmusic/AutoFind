# Key-accuracy metrics, the same rules as Test/Benchmark.h (relative = same notes, other home note; fifth = next pair
# round the circle, same mode; top-2 = the right pair is the first or the runner-up guess).
import numpy as np
def rel_of(r,m): return np.where(m==1,(r+3)%12,(r+9)%12)
def relation(pr,pm,r,m):
    ex=(pr==r)&(pm==m); rl=(pm!=m)&(pr==rel_of(r,m)); fi=(pm==m)&np.isin((pr-r)%12,[5,7])
    return ex,rl,fi
def pair_from_S(S,mb):
    """S: N,12,2 scores (candidate root, major/minor). Pair first (a key + its relative minor), then which is home, with a
    major lean mb. Returns key, mode, runner-up pair's key, mode, and the two pair probabilities."""
    maj=S[:,:,0]; mn=np.roll(S[:,:,1],-9,axis=1)
    ps=np.logaddexp(maj,mn); o=np.argsort(-ps,1); n=np.arange(len(S))
    def pick(k):
        ismaj=maj[n,k]+mb>mn[n,k]; return np.where(ismaj,k,(k+9)%12),np.where(ismaj,0,1)
    pr,pm=pick(o[:,0]); ar,am=pick(o[:,1])
    Z=np.logaddexp.reduce(np.concatenate([maj,mn],1),1)
    return pr,pm,ar,am,np.exp(ps[n,o[:,0]]-Z),np.exp(ps[n,o[:,1]]-Z)
def report(R,C,out,name=''):
    pr,pm,ar,am,p1,p2=out[:6]; r=R[:,0]; m=R[:,1]
    ex,rl,fi=relation(pr,pm,r,m); ex2,rl2,_=relation(ar,am,r,m)
    rel=ex|rl; fif=rel|fi; top2=rel|ex2|rl2
    def pc(a,mask=None):
        a=a if mask is None else a[mask]; return 100*a.mean() if len(a) else float('nan')
    s='%-10s n=%d exact %.1f | +relative %.1f | +fifth %.1f | top-2 %.1f | major exact %.1f (n=%d) minor exact %.1f'%(name,len(r),pc(ex),pc(rel),pc(fif),pc(top2),pc(ex,m==0),(m==0).sum(),pc(ex,m==1))
    C=np.array(C)
    s+='\n   '+'  '.join('%s %.0f/%.0f/%.0f/%.0f (n=%d)'%(c,pc(ex,C==c),pc(rel,C==c),pc(fif,C==c),pc(top2,C==c),(C==c).sum()) for c in sorted(set(C)))
    return s, dict(exact=pc(ex),rel=pc(rel),fifth=pc(fif),top2=pc(top2),maj=pc(ex,m==0),minr=pc(ex,m==1),
                   cats={c:(pc(ex,C==c),pc(rel,C==c),pc(fif,C==c),pc(top2,C==c),int((C==c).sum())) for c in sorted(set(C))})
