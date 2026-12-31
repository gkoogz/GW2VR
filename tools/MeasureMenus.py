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
STOPS=('VR capture stopped.', 'Depth fallback.')
KEYS=('before','ui','submitted','masks','ready','rejected','modal','maxAgeMs',
      'menu','prompt','maxStack','changedTargets','deferred')
GESTURES=('watched','opened','closed','cameraWait','inherited')

def counts(keys,values):
    out={k:int(v) if v is not None else None for k,v in zip(keys,values,strict=True)}
    if any(v is not None and v>0xffffffff for v in out.values()):
        raise ValueError('Counter exceeds the expected unsigned range')
    return out

def read(lines):
    result=None
    pending=None
    window=None
    boundary='launch'
    for line in lines:
        if not line.endswith('\n'):continue  # An active log may end mid-write.
        match=LINE.fullmatch(line.rstrip('\r\n'))
        if not match:continue
        ts,channel,s=match.groups()
        if channel=='Host' and s.startswith('GW2VR ') and ' starts' in s:
            run=START.fullmatch(s)
            result={'version':run[1],'groups':[],'unpaired':0,'reports':0,'holds':None,'holdReports':0,
                    'gestureReports':0,'invalid':0,'clicks':None,'stops':0} if run else None
            pending=window=None
            boundary='launch'
            continue
        if result is None or channel!='GW2 VR':continue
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
            if not depth:result['unpaired']+=1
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
            else:result['invalid']+=1
        if not depth:continue
        row=RELIEF.fullmatch(s)
        if not row:
            result['invalid']+=1
            continue
        if previous is None:
            result['unpaired']+=1
            continue
        # Two writes from one HUD report must be adjacent. Reject a late
        # orphan even if no other recognized message intervened.
        try:
            lag=(datetime.fromisoformat(ts)-datetime.fromisoformat(previous[0])).total_seconds()
        except ValueError:
            result['invalid']+=1
            continue
        if not 0<=lag<=1:
            result['unpaired']+=1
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
        window['last']=latest
        window['samples']+=1
        result['reports']+=1
    if not result:raise ValueError('No complete standalone launch marker for this reader')
    if pending:result['unpaired']+=1
    return result

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log',type=Path)
    args=parser.parse_args()
    with args.log.open('r',encoding='utf-8-sig',errors='replace') as source:
        print(json.dumps(read(source),sort_keys=True))

if __name__=='__main__':main()
