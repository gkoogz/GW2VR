"""Summarize one GW2VR.log session without copying private log contents.

Five-second windows measure distinct clocks. The rates count game presentations,
new geometry, distinct player animation samples and submitted stereo pairs.
They cannot tell us how many pictures the headset physically displayed.
"""
from pathlib import Path
import argparse
from collections import Counter
from datetime import datetime
import re
import statistics

BEGIN=re.compile(r'Stereo window (\d+)\. Intervals (\d+), fresh (\d+), .*?elapsed ([\d.]+) ms, p95 ([\d.]+) ms, peak ([\d.]+) ms,.*?World age mean ([\d.]+)')
PART=re.compile(r'\b(Stereo targets|Stereo work|Game posts|Player cadence|Player motion|Player frames|Actor|GPU parts|Rhythm|Frame steps|Image order|Card|Rolling scenery|Scenery light|Quiet scenes) (\d+)\. ')
RATE=1000.
def windows(lines):
    current=None
    last=0
    session=0
    foreground=True
    changed=None
    def timestamp(line):
        try:
            return datetime.strptime(line[:23],'%Y-%m-%d %H:%M:%S.%f')
        except ValueError:
            return None
    for line in lines:
        # Only the dedicated transition notices count. A steering report
        # can repeat the reason many times after a focus change.
        if 'Focus returned after ' in line or ('Guild Wars 2 is in the background.' in line and
                                               line.rstrip().endswith('Guild Wars 2 is in the background.')):
            foreground='Focus returned after ' in line
            changed=timestamp(line)
            continue
        m=BEGIN.search(line)
        if m:
            if current is not None:
                yield current
            serial,n,fresh,ms,p95,peak,age=map(float,m.groups())
            if serial<=last:
                session+=1
            last=serial
            if not n or not ms:
                current=None
                continue
            end=timestamp(line)
            state='foreground' if foreground else 'background'
            if changed and end and (end-changed).total_seconds()<=ms/RATE+.05:
                state='transition'
            current=dict(session=session,serial=int(serial),focus=state,closed_at=end,seconds=ms/RATE,stereo=n*RATE/ms,
                         fresh=fresh*RATE/ms,p95=p95,peak=peak,age=age,pairs=n)
            continue
        if current is None:
            continue
        m=PART.search(line)
        if not m or int(m[2])!=current['serial']:
            continue
        key=m[1]
        tail=line[m.end():]
        def read(pattern,*names):
            found=re.search(pattern,tail)
            if found:
                current.update(zip(names,map(float,found.groups())))
        if key=='Game posts':
            read(r'Intervals (\d+) in ([\d.]+) ms','posts','post_ms')
            read(r'Longest ([\d.]+) ms','game_peak')
            if current.get('post_ms'):
                current['game']=RATE*current['posts']/current['post_ms']
        elif key=='Stereo targets':
            read(r'World (\d+) x (\d+), display (\d+) x (\d+), adaptive (\d+)',
                 'world','world_height','eye','eye_height','adaptive')
        elif key=='Player frames' and tail.startswith('Game frames'):
            read(r'Game frames (\d+)\. Pose shown (\d+)','player_game','player_shown')
            if 'player_shown' in current:
                current['shown_rate']=current['player_shown']/current['seconds']
            read(r'Shown of moving (\d+)/(\d+), turning (\d+)/(\d+), still (\d+)/(\d+)',
                 'moving_shown','moving','turning_shown','turning','still_shown','still')
            read(r'Overtaken (\d+), held for a scene (\d+), withheld (\d+), incomplete (\d+), expired (\d+), not copied (\d+)',
                 'overtaken','held','withheld','incomplete','expired','not_copied')
        elif key=='Player cadence':
            read(r'Continuous intervals / changes (\d+)/(\d+).*?ms (\d+)/(\d+)\. Longest ([\d.]+) ms',
                 'continuous','new_poses','held100','held200','hold')
            if 'new_poses' in current:
                current['pose']=current['new_poses']/current['seconds']
        elif key=='Actor':
            read(r'Changes / backward / mixed / eye mismatch \d+/(\d+)/(\d+)/(\d+)','backward','mixed','mismatch')
        elif key=='Stereo work':
            read(r'GPU eye spans \d+, mean ([\d.]+) peak ([\d.]+) ms','gpu','gpu_peak')
        elif key=='Quiet scenes':
            current['pace']=-1  # do not silently classify an incomplete report as full speed
            read(r'Rate (\d+), posts (\d+), settled (\d+), skips (\d+), interrupted (\d+), latest (\d+)\.',
                 'pace','observed','settled','deferred','interrupts','latest')
        elif key=='Scenery light':
            read(r'Requested (\d+)','light_requested')
            # Early pilot recordings counted reads from an older scene
            # here. They are not new pairs shaded by the automatic mode.
            legacy='across scenes' in tail
            current['paused' if legacy else 'across']=0
            read(r'[Aa]ctive (\d+), first eyes recorded (\d+), reprojected (\d+), (?:across scenes|auto direct) (\d+), '
                 r'bypassed (\d+), accepted per mille (-?\d+) over (\d+) probes, resident (\d+) MiB',
                 'light_rate','anchors','reused','across' if legacy else 'paused','bypassed','accepted','probes','resident')
        elif key=='Player motion':
            read(r'Shown at an age of ([\d.]+) ms, p90 ([\d.]+), newest pose ([\d.]+)','pose_age','pose_p90','newest')
        elif key=='GPU parts':
            for label in ('light','solid','mirror','effects','interface','smooth edges'):
                read(r'\b'+re.escape(label)+r' ([\d.]+)',label)
        elif key=='Rhythm':
            for label in ('first','second','third','later'):
                read(r'\b'+label+r' ([\d.]+)/[\d.]+ \(([1-9]\d*)\)',label,'n_'+label)
        elif key=='Frame steps':
            read(r'blocked in xrEndFrame ([\d.]+)/([\d.]+)\.','end','end_peak')
        elif key=='Card':
            # CardLedger attributes overlap to the higher priority eyes.
            # This is a division of elapsed time, never a utilization sample.
            read(r'Of each second the game (\d+) ms, eyes (\d+), neither (\d+), over ([\d.]+) s\.',
                 'card_game','card_eyes','card_other','card_time')
            read(r'Not measured (\d+) game pictures, (\d+) of (\d+) eye pairs\.',
                 'card_game_missing','card_eye_missing','card_count')
            read(r'Game pictures (\d+) at ([\d.]+) ms','card_pictures','card_picture')
            read(r'the card waited for us ([\d.]+) / [\d.]+ ms, was busy elsewhere or held back ([\d.]+) / ',
                 'card_wait','card_busy')
            current['card_mix']='Order changed' in tail
        elif key=='Rolling scenery':
            read(r'Scenes (\d+), limit MiB (\d+) to (\d+), peak charged MiB (\d+), above 512 on (\d+)\. '
                 r'Refused slots / records / memory only (\d+)/(\d+)/(\d+)\.',
                 'scenes','cap_min','cap_max','charge','extended','slots','records','memory')
        elif key=='Image order':
            current['order']=tail.partition(',')[0]
    if current is not None:
        yield current


def movement(w):
    if 'turning' not in w:
        return 'unknown'
    total=w['moving']+w['turning']+w['still']
    if not total:
        return 'unknown'
    if w['moving']>=.2*total and w['turning']>=.2*total:
        return 'mixed'
    if w['moving']>=.5*total:
        return 'moving'
    if w['turning']>=.5*total:
        return 'turning'
    if w['still']>=.9*total:
        return 'still'
    return 'other'


def shared_card_clock(w):
    # Use comparable windows only. Count gaps inside a bracket as belonging
    # to that bracket. Do not infer encoder or compositor costs from them.
    parts=('card_game','card_eyes','card_other')
    return (all(k in w and 0<=w[k]<=1000 for k in parts) and
            abs(sum(w[k] for k in parts)-1000)<=1 and w.get('card_pictures',0)>=2 and
            not w.get('card_mix') and w.get('card_game_missing')==0 and w.get('card_eye_missing')==0 and
            'card_time' in w and w['seconds']>=1 and abs(w['seconds']-w['card_time'])<.1*w['seconds'] and
            abs(w.get('card_count',0)-w['pairs'])<=max(2,.05*w['pairs']))


def scenery_groups(rows):
    # Split by actual limit, movement and both sizes. A transition window
    # or a reader that missed one of the reports cannot count as evidence.
    groups={}
    for w in rows:
        if (not w.get('scenes') or w['focus']!='foreground' or w['seconds']<4.
                or w['cap_min']!=w['cap_max'] or w['cap_min'] not in (512,768,1024)
                or w['extended']>w['scenes'] or not w.get('world') or not w.get('eye')):
            continue
        k=(w['session'],int(w['eye']),int(w['world']),int(w['adaptive']),movement(w),int(w['cap_min']))
        groups.setdefault(k,[]).append(w)
    return groups


def lighting_groups(rows):
    """Keep different sessions, target sizes and movement classes apart.

    Counts are from left-eye submissions. Reject incomplete reports and
    windows spanning a toggle. A zero probe count is not zero coverage.
    """
    groups={}
    for w in rows:
        if (w['focus']!='foreground' or not 4.<w['seconds']<7.
                or not w.get('world') or not w.get('eye') or 'light' not in w or 'gpu' not in w
                or 'light_rate' not in w or w['across']>w['reused']
                or (w['probes'] and not 0<=w['accepted']<=1000)):
            continue
        rate=int(w['light_rate'])
        pace=int(w.get('pace',0))
        if rate not in (0,1,2) or pace not in (0,1,2):
            continue
        if 'pace' in w:
            if (not 0<=w['deferred']<=w['settled']<=w['observed'] or not w.get('posts') or
                    abs(w['posts']-w['observed'])>max(4,.05*w['posts']) or
                    w['latest']>=(54 if pace==1 else 72) or not pace and w['deferred']):
                continue
            w=dict(w,quiet_percent=100*w['settled']/w['posts'],skip_percent=100*w['deferred']/w['posts'])
        attempts=w['anchors']+w['reused']+w['bypassed']+w['paused']
        if (not rate and attempts) or (rate and abs(w['pairs']-attempts)>max(4,.05*w['pairs'])):
            continue
        if w['probes']:
            w=dict(w,coverage=w['accepted']/10)
        k=(w['session'],int(w['eye']),int(w['world']),int(w['adaptive']),movement(w),rate,pace)
        groups.setdefault(k,[]).append(w)
    return groups


def report(rows):
    def med(data,key):
        sample=[w[key] for w in data if key in w]
        return f'{statistics.median(sample):6.2f}' if sample else '   n/a'
    print(f'{len(rows)} windows, {sum(w["seconds"] for w in rows):.1f} s. '
          'Median rates per second and frame times in ms. p95 is the median of the window p95s.')
    sizes=Counter((int(w['eye']),int(w['world']),int(w['adaptive'])) for w in rows if 'eye' in w)
    print('Display / world / adaptive:',', '.join(f'{a}/{b}/{c} ({n})' for (a,b,c),n in sizes.most_common(10)))
    print('Group         n    game stereo  world  poses    p95    age   pose    GPU  light  xrEnd')
    for category in ('all','still','moving','turning','mixed','other','unknown'):
        group=[w for w in rows if category=='all' or movement(w)==category]
        if group:
            print(f'{category:<10} {len(group):4d} '+' '.join(med(group,k) for k in
                ('game','stereo','fresh','pose','p95','age','pose_age','gpu','light','end')))
    lighting=lighting_groups(rows)
    if lighting:
        print('session eye world scale_control movement lighting_mode scenery_mode windows game/s worlds/s shown_poses/s stereo/s '
              'p95_ms age_ms pose_age_ms gpu_ms light_ms reuse_percent quiet_percent deferred_percent probes anchors reads other_scenes auto_direct bypassed')
        for key,group in sorted(lighting.items()):
            print(*key,len(group),*(med(group,k) for k in
                  ('game','fresh','shown_rate','stereo','p95','age','pose_age','gpu','light','coverage','quiet_percent','skip_percent')),
                  *(int(sum(w[k] for w in group)) for k in ('probes','anchors','reused','across','paused','bypassed')))
    groups=scenery_groups(rows)
    if groups:
        print('Scenery in foreground, steady limit. Refusals count offers, not holes.')
        print('run display world adaptive activity MiB windows scenes above512 peakMiB slot record memory stereo worlds/s p95 age')
        for key,group in sorted(groups.items()):
            totals=[int(sum(w[k] for w in group)) for k in ('scenes','extended','slots','records','memory')]
            print(*key,len(group),*totals[:2],int(max(w['charge'] for w in group)),*totals[2:],
                  *(med(group,k) for k in ('stereo','fresh','p95','age')))
    print('By focus state, excluding incomplete boundary windows from each side')
    for state in ('foreground','background','transition'):
        group=[w for w in rows if w['focus']==state]
        if not group:
            continue
        seconds=sum(w['seconds'] for w in group)
        holds=sum(w.get('held100',0) for w in group)
        print(f'{state:11s} {len(group):3d} windows, {seconds:5.1f} s, {holds:.0f} holds >=100 ms '
              f'({60*holds/seconds:.2f}/min), median p95 {med(group,"p95")} ms, '
              f'pairs/s {med(group,"stereo")}, poses/s {med(group,"pose")}, end frame {med(group,"end")} ms')
        print('  Median peak ms per window, game '+med(group,'game_peak')+', GPU '+med(group,'gpu_peak')+
              ', xrEndFrame '+med(group,'end_peak')+', submitted pairs '+med(group,'peak'))
        common=[w for w in group if shared_card_clock(w)]
        if any('card_mix' in w for w in group):
            print(f'  Shared GPU clock, {len(common)}/{len(group)} comparable windows')
        if common:
            for k in ('card_game','card_eyes','card_other'):
                # Normalize by the matching submission rate, not the refresh
                # rate or number of distinct worlds. Both clocks are rounded.
                equivalent=statistics.median(w[k]/w['stereo'] for w in common)
                print(f'    {k[5:]:6s} {med(common,k)} ms/s, about {equivalent:5.2f} ms per pair')
            print('    Median game frame, excluding overlaps with eyes:',med(common,'card_picture'),'ms')
            print('    Overlap goes to eyes. Other includes gaps and work outside both brackets.')
    for label in ('moving','turning','still'):
        shown=sum(w.get(label+'_shown',0) for w in rows)
        total=sum(w.get(label,0) for w in rows)
        if total:
            print(f'  {label} poses displayed {int(shown)}/{int(total)} ({100*shown/total:.1f}%)')
    keys=('held100','held200','backward','mixed','mismatch','overtaken','withheld','incomplete','not_copied')
    print('Reported totals:',', '.join(f'{k} {int(sum(w.get(k,0) for w in rows))}' for k in keys if any(k in w for w in rows)))
    if any('first' in w for w in rows):
        print('By pair after a fresh world:',', '.join(k+' '+med(rows,k) for k in ('first','second','third','later')))
    print('GPU parts, ms:',', '.join(k+' '+med(rows,k) for k in ('solid','light','mirror','effects','interface','smooth edges')))
    print('Worst intervals:',', '.join(f'#{w["serial"]} {w["peak"]:.1f}' for w in sorted(rows,key=lambda w:-w['peak'])[:5]))


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log',type=Path)
    parser.add_argument('--session',type=int,help='Zero-based index after restarts, last by default')
    parser.add_argument('--start',type=int,default=0,help='First stereo window to include')
    parser.add_argument('--end',type=int,default=2**32,help='Last stereo window to include')
    parser.add_argument('--focus',choices=['foreground','background','transition'])
    args=parser.parse_args()
    with args.log.open(encoding='utf-8',errors='replace') as f:
        rows=list(windows(f))
    if not rows:
        parser.error('No complete stereo windows')
    which=rows[-1]['session'] if args.session is None else args.session
    data=[w for w in rows if w['session']==which and args.start<=w['serial']<=args.end and
          (not args.focus or w['focus']==args.focus)]
    if not data:
        parser.error('No windows in requested range')
    print(f'Session {which}, windows {data[0]["serial"]} to {data[-1]["serial"]}')
    report(data)


if __name__=='__main__':
    main()
