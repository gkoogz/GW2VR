"""Read only the most recent standalone player's numeric menu counters.

There is no menu text, screenshot or pointer position in the output. These
are pooled observations of prepared HUDs. A popup can span many pictures
and a short interaction may fall between reports or after the last one.
"""
from __future__ import annotations
from datetime import datetime
import argparse
import json
from pathlib import Path
import re
if __package__:
    from .RecoveryReport import records
else:
    from RecoveryReport import records

LINE=re.compile(r'^(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d{3})\s+\[(Host|GW2 VR)\]\s+\[INFO\]\s+(.*)$')
START=re.compile(r'GW2VR (\d+(?:\.\d+){2,3}) starts on its own\.')
HUD=re.compile(
    r'True VR interface\. HUD (\d+), UI (\d+), submitted (\d+), masks (\d+), ready (\d+), rejected (\d+), '
    r'frames with labels \d+, maximum simultaneous labels \d+\. Native range quads \d+, placed \d+\. '
    r'Compass frames \d+, dark source \d+\. Modals (\d+), max decode age (\d+) ms\. '
    r'Newer packets queued \d+, advanced \d+, fallback \d+, busy writer \d+\.')
RELIEF=re.compile(
    r'HUD depth\. Frames with menus (\d+), confirmations (\d+), most simultaneous panels (\d+)\. '
    r'Changed window targets (\d+)\.(?: Window reads deferred (\d+)\.)?')
INPUT=re.compile(
    r'Right clicks\. Watched for a menu (\d+), seen open (\d+), seen closed (\d+), head camera waited (\d+) frames\. '
    r'Cursor polls during a click \d+, free \d+, moved to the hover \d+\.(?: Already open on entry (\d+)\.)?')
# Split right presses come from a separate release-time report. Most can
# be world turns. An aggregate is never proof of an inventory interaction.
HOLDS=re.compile(
    r'Right holds\. Reserved (\d+), taps (\d+), unarmed \d+, other button or modifier \d+, busy \d+, '
    r'other cursor capture \d+\. Began on interface (\d+) \(of these beside its text (\d+)\), '
    r'world (\d+) \(of these with no picture to ask (\d+)\)\. Not a click: moved (\d+), cursor moved (\d+), '
    r'too long (\d+) \(longest \d+ ms\), not isolated \d+, queue \d+\. Turn inside click tolerance \d+\.')
RESERVED=('reserved','taps','interface','beside','world','unseen','moved','cursorMoved','tooLong')
DIALOG=re.compile(
    r'Dialog depth\. Shape (\d+), tiles (\d+)\. Flat primary (\d+), missing list (\d+), page (\d+), '
    r'shape (\d+), bounds (\d+), ink (\d+)\. Drops (\d+), one-frame dips (\d+)\.'
    r'(?: Late lists (\d+), framed decisions with veil (\d+), without (\d+)\. '
    r'Flat at entry (\d+), prior unknown (\d+)\.)?')
PROOF=('byShape','byTiles','primary','missing','page','shape','bounds','ink','dropped','oneFrame')
CROSS=('listed','dimmedShape','plainShape','flatEntry','flatUnknown')
STOPS=('VR capture stopped.', 'Depth fallback.')
KEYS=('before','ui','submitted','masks','ready','rejected','modal','maxAgeMs',
      'menu','prompt','maxStack','changedTargets','deferred')
GESTURES=('watched','opened','closed','cameraWait','inherited')

def counts(keys,values):
    out={k:int(v) if v is not None else None for k,v in zip(keys,values,strict=True)}
    if any(v is not None and v>0xffffffff for v in out.values()):
        raise ValueError('Counter exceeds the expected unsigned range')
    return out

def read(lines, *, intervals=False):
    result=None
    pending=None
    window=None
    boundary='launch'
    extra=None
    last_stamp=None
    for line in lines:
        if not line.endswith('\n'):continue  # An active log may end mid-write.
        match=LINE.fullmatch(line.rstrip('\r\n'))
        if not match:continue
        ts,channel,s=match.groups()
        if channel=='Host' and s.startswith('GW2VR ') and ' starts' in s:
            run=START.fullmatch(s)
            result={'version':run[1],'groups':[],'unpaired':0,'reports':0,'holds':None,'holdReports':0,
                    'gestureReports':0,'invalid':0,'clicks':None,'stops':0} if run else None
            pending=window=extra=None
            last_stamp=None
            if intervals and result is not None:
                result['intervals']=[]
            boundary='launch'
            continue
        if result is None or channel!='GW2 VR':continue
        after,extra=extra,None
        if s.startswith('Dialog depth.'):
            if after is None:
                result['unpaired']+=1
            else:
                try:
                    if not 0<=(datetime.fromisoformat(ts)-after).total_seconds()<=1:
                        result['unpaired']+=1
                        continue
                    row=DIALOG.fullmatch(s)
                    if not row:raise ValueError('Unrecognized proof')
                    p=counts(PROOF,row.groups()[:len(PROOF)])
                    snap=window['last']
                    flat=snap['modal']-snap['prompt']
                    if row[len(PROOF)+1] is not None:
                        cross=counts(CROSS,row.groups()[len(PROOF):])
                        if (not p['byShape']<=cross['dimmedShape']<=snap['modal'] or
                            cross['plainShape']>snap['ready']-snap['modal'] or
                            not cross['dimmedShape']+cross['plainShape']<=cross['listed']<=snap['ready'] or
                            cross['flatEntry']+cross['flatUnknown']+p['dropped']>flat):
                            raise ValueError('Inconsistent decision shape totals')
                        p.update(cross)
                    if not snap['modal'] and not p.get('plainShape'):
                        raise ValueError('No decision evidence')
                    if (p['byShape']+p['byTiles']!=snap['prompt'] or
                        sum(p[k] for k in PROOF[2:8])!=flat or
                        not p['oneFrame']<=p['dropped']<=min(flat,snap['prompt'])):
                        raise ValueError('Inconsistent proof')
                    window['proof']=p
                except ValueError:
                    result['invalid']+=1
        if s.startswith('Right holds.'):
            held=HOLDS.fullmatch(s)
            result['holds']=counts(RESERVED,held.groups()) if held else None
            if held:result['holdReports']+=1
            else:result['invalid']+=1
        if s.startswith('Right clicks.'):
            click=INPUT.fullmatch(s)
            if click:
                result['clicks']=counts(GESTURES,click.groups())
                result['gestureReports']+=1
            else:
                result['invalid']+=1
                result['clicks']=None
        depth=s.startswith('HUD depth.')
        previous=pending
        if pending:
            pending=None
            if not depth:
                result['unpaired']+=1
                last_stamp=None
        if s.startswith(STOPS):
            window=None
            boundary='stop'
            result['stops']+=1
        # HudExtract can be cleared at a map or loading screen before
        # any periodic report sees the smaller numbers. Mode and scale can
        # instead preserve old counts. Split evidence at observed boundaries
        # and keep the actual snapshots. Never synthesize a zero baseline.
        if s.startswith(('Game phase ', 'Render state ', 'OpenXR stereo active at ')):
            window=None
            boundary='phase' if s.startswith('Game phase ') else (
                'state' if s.startswith('Render state ') else 'stereo')
        if s.startswith('True VR interface.'):
            row=HUD.fullmatch(s)
            if row:pending=(ts,row.groups())
            else:
                result['invalid']+=1
                last_stamp=None
        if not depth:continue
        row=RELIEF.fullmatch(s)
        if not row:
            result['invalid']+=1
            last_stamp=None
            continue
        if previous is None:
            result['unpaired']+=1
            last_stamp=None
            continue
        # Two writes from one HUD report must be adjacent. Reject a late
        # orphan even if no other recognized message intervened.
        try:
            stamp=datetime.fromisoformat(ts)
            lag=(stamp-datetime.fromisoformat(previous[0])).total_seconds()
        except ValueError:
            result['invalid']+=1
            last_stamp=None
            continue
        if not 0<=lag<=1:
            result['unpaired']+=1
            last_stamp=None
            continue
        latest=counts(KEYS,previous[1]+row.groups())
        if (latest['prompt']>latest['modal'] or latest['modal']+latest['menu']>latest['ready']
            or latest['maxStack']>4 or latest['ready']>latest['submitted']):
            result['invalid']+=1
            window=None
            boundary='invalid'
            continue
        if window is not None:
            prior=window['last']
            if any((latest[k] is None)!=(prior[k] is None) or
                   (latest[k] is not None and latest[k]<prior[k]) for k in KEYS):
                window=None
                boundary='counter'
        if window is None:
            window=dict(first=latest,last=latest,samples=0,boundary=boundary)
            result['groups'].append(window)
        elif intervals and last_stamp is not None:
            # Only adjacent snapshots near the ten second reporting period.
            # Modal is a classification, never the length of a popup.
            ms=round((stamp-last_stamp).total_seconds()*1000)
            delta={k:latest[k]-window['last'][k] for k in ('ready','menu','modal','prompt')}
            if (8000<=ms<=13000 and delta['ready'] and
                delta['prompt']<=delta['modal'] and delta['modal']+delta['menu']<=delta['ready']):
                result['intervals'].append(dict(group=len(result['groups'])-1,
                    endReport=result['reports']+1,ms=ms,**delta))
        last_stamp=stamp
        window['last']=latest
        # Do not inherit a reason from an older report or impute a zero
        # to a player that predates these counters.
        window['proof']=None
        extra=stamp
        window['samples']+=1
        result['reports']+=1
    if not result:raise ValueError('No complete standalone launch marker for this reader')
    if pending:result['unpaired']+=1
    return result

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('paths',nargs='+',type=Path,help='Add-on folder or log files oldest first')
    parser.add_argument('--intervals',action='store_true',help='Also report adjacent ten-second counter changes')
    args=parser.parse_args()
    try:
        print(json.dumps(read(records(args.paths),intervals=args.intervals),sort_keys=True))
    except OSError:
        parser.error('Cannot read the requested logs.')
    except ValueError as exc:
        parser.error(f'{exc}. Include the previous log if the file rotated.')

if __name__=='__main__':main()
