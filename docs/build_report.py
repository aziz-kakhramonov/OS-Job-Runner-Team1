from reportlab.lib import colors
from reportlab.lib.enums import TA_LEFT
from reportlab.lib.styles import getSampleStyleSheet, ParagraphStyle
from reportlab.lib.units import mm
from reportlab.platypus import SimpleDocTemplate, Paragraph, Spacer, Table, TableStyle, Preformatted, PageBreak
from reportlab.graphics.shapes import Drawing, Rect, String, Line, Polygon
from xml.sax.saxutils import escape
from pathlib import Path
out=Path(__file__).resolve().parent.parent / 'report.pdf'
styles=getSampleStyleSheet()
navy=colors.HexColor('#18344d'); muted=colors.HexColor('#536578'); blue=colors.HexColor('#e9f1f6')
styles.add(ParagraphStyle(name='BodyOS',fontName='Helvetica',fontSize=10,leading=14,spaceAfter=7,textColor=navy))
styles.add(ParagraphStyle(name='HeadingOS',fontName='Helvetica-Bold',fontSize=14,leading=18,spaceBefore=10,spaceAfter=7,textColor=navy))
styles.add(ParagraphStyle(name='SmallOS',fontName='Helvetica',fontSize=8.7,leading=11,spaceAfter=5,textColor=muted))
styles.add(ParagraphStyle(name='CodeOS',fontName='Courier',fontSize=8.4,leading=11,spaceAfter=6,textColor=navy,backColor=colors.HexColor('#f1f4f6'),borderPadding=7))
styles.add(ParagraphStyle(name='TableOS',fontName='Helvetica',fontSize=9,leading=12,textColor=navy))
story=[]
def p(t,sty='BodyOS'):story.append(Paragraph(t,styles[sty]))
def h(t):p(t,'HeadingOS')
def code(t):story.append(Preformatted(t,styles['CodeOS']))
def table(rows,widths):
 t=Table([[Paragraph(escape(str(v)),styles['TableOS']) for v in row] for row in rows],colWidths=widths,repeatRows=1)
 t.setStyle(TableStyle([('BACKGROUND',(0,0),(-1,0),blue),('VALIGN',(0,0),(-1,-1),'TOP'),('LINEBELOW',(0,0),(-1,0),.8,navy),('LINEBELOW',(0,1),(-1,-1),.25,colors.HexColor('#cbd5df')),('TOPPADDING',(0,0),(-1,-1),5),('BOTTOMPADDING',(0,0),(-1,-1),5)]));story.append(t);story.append(Spacer(1,5))
p('Distributed Job Runner','Title')
p('SOC 3010 Operating Systems | Inha University in Tashkent | Fall 2026','SmallOS')
p('Azizbek Qahramonov · U2410191 · Section 004','BodyOS')
p('<b>Development report.</b> Registered team: Team 1 (T1). Team package submitted on eClass on 15 December 2026; individual submission was not approved. Final ownership remains unconfirmed. Earlier development traces use T0. Local development used Debian 13; the Team 1 build passed 13/13 on the Ubuntu host. Two Ubuntu 24.04 LTS VMs were used for distributed testing on 15 December 2026.','SmallOS')
h('1. Design in one diagram')
d=Drawing(490,167)
def box(x,y,w,hh,title,sub):
 d.add(Rect(x,y,w,hh,rx=5,ry=5,strokeColor=navy,fillColor=blue));d.add(String(x+w/2,y+hh-16,title,textAnchor='middle',fontName='Helvetica-Bold',fontSize=10,fillColor=navy));d.add(String(x+w/2,y+hh-30,sub,textAnchor='middle',fontName='Helvetica',fontSize=8,fillColor=navy))
def arrow(x1,y1,x2,y2,label='',lx=None,ly=None):
 d.add(Line(x1,y1,x2,y2,strokeColor=muted,strokeWidth=1.2));
 import math
 a=math.atan2(y2-y1,x2-x1);d.add(Polygon([x2,y2,x2-6*math.cos(a-.45),y2-6*math.sin(a-.45),x2-6*math.cos(a+.45),y2-6*math.sin(a+.45)],fillColor=muted,strokeColor=muted))
 if label:d.add(String(lx if lx is not None else (x1+x2)/2,ly if ly is not None else (y1+y2)/2+5,label,fontSize=8,fillColor=muted,textAnchor='middle'))
d.add(Rect(5,8,274,151,strokeColor=muted,strokeDashArray=[3,3],fillColor=None));d.add(Rect(295,8,190,151,strokeColor=muted,strokeDashArray=[3,3],fillColor=None));d.add(String(15,145,'VM 1 / Ubuntu (os-server)',fontName='Helvetica-Bold',fontSize=9,fillColor=navy));d.add(String(305,145,'VM 2 / Ubuntu (os-worker)',fontName='Helvetica-Bold',fontSize=9,fillColor=navy))
box(15,84,105,45,'Client','CLI requests');box(162,84,106,45,'Server','threads + job table');box(162,20,106,45,'Disk','jobs.log + out/');box(333,84,137,45,'Worker','poll + K slots');box(333,20,137,45,'Child process','/bin/sh -c command');arrow(120,106,162,106,'TCP',141,116);arrow(162,97,120,97);arrow(268,107,333,107,'TCP',300,116);arrow(333,97,268,97);arrow(215,84,215,65);arrow(401,84,401,65,'fork/exec',438,72);arrow(392,65,392,84)
story.append(d)
p('Server owns the in-memory queue and the journal. Client connections have their own threads; one mutex protects state and scheduling. Workers use nonblocking pipe reads and poll to manage K child process groups. The worker connects to the server. The diagram shows a client on VM 1; in the distributed test, the client ran on the Ubuntu host against 192.168.122.216:5000. Worker VM: 192.168.122.98.')
h('2. The protocol')
p('TCP messages are newline terminated; commands and worker output use hexadecimal encoding (a dash means empty data). The only binary response is DATA n, immediately followed by n bytes. Command limit: 1900 bytes; captured output limit: 65,536 bytes (remaining output is drained).')
table([['Sender / message','Fields and response'],['Client: SUBMIT','timeout priority command_hex → OK id'],['Client: STATUS','id → OK id state [code]'],['Client: CANCEL','id → OK id CANCELLED or ERR id ALREADY FINISHED'],['Client: FETCH','id → DATA n + n raw bytes; NOTFIN id NOT FINISHED if unfinished'],['Server errors','UNKNOWN id UNKNOWN; ERROR description; client maps to exit codes'],['Worker: WORKER','K; registers worker (no separate acknowledgement)'],['Server: RUN / STOP','RUN id timeout command_hex; STOP id; worker sends RESULT'],['Worker: RESULT','id state_number code output_hex; server stores output and frees slot']],[130,360])
story.append(PageBreak())
h('3. The policy and a trace that proves it')
p('The scheduler picks the queued job with the highest effective priority, which increases by one every five seconds up to 9. Equal priorities are resolved by submission order, so an old job eventually reaches the maximum priority and cannot be overtaken by newer jobs of equal priority.')
p('Real local development trace (T0): a blocker occupied the only slot; priority 9 was submitted after priority 0, but was dispatched first.')
code('server: dispatch T0-1 priority=0 effective=0\nserver: finished T0-1 DONE 0\nserver: dispatch T0-3 priority=9 effective=9\nserver: finished T0-3 DONE 0\nserver: dispatch T0-2 priority=0 effective=0\nserver: finished T0-2 DONE 0')
p('Aging test: T0-2 waited while a seven-second job ran; the later T0-3 had base priority 1. At dispatch the aged job reached effective priority 1 and won the FIFO tie.')
code('server: dispatch T0-2 priority=0 effective=1\nserver: finished T0-2 DONE 0\nserver: dispatch T0-3 priority=1 effective=1\nserver: finished T0-3 DONE 0')
h('4. Part 2: the journal')
p('The original journal.h is included unchanged. SUBMIT contains the ID, timeout, priority and hex command; STATE contains ID, numeric state and code. States: 0 QUEUED, 1 RUNNING, 2 DONE, 3 KILLED TIMEOUT, 4 KILLED SIGNAL, 5 CANCELLED.')
code('STATE T1-4 1 0  # RUNNING\nSTATE T1-4 0 0  # QUEUED\nSTATE T1-4 1 0  # RUNNING\nSTATE T1-4 2 0  # DONE')
p('Actual Team 1 journal excerpt, annotated with state names.')
p('The server calls journal_append before accepting a job or applying its new state. Finished output is written and synchronized before recording the terminal state. At restart, replay reconstructs the table from complete lines; journal_open truncates a torn last line. RUNNING entries are journalled back to QUEUED. The next ID follows the largest replayed ID; only then does the server listen.')
p('A command such as <font name="Courier">printf x &gt;&gt; payments.txt</font> must not run twice because it appends a second entry. Recovery provides at-least-once execution, not exactly-once side effects. Worker restart is manual.')
h('5. One real failure')
p('An additional test sent only the beginning of a TCP RUN message, then sent SIGTERM to the worker. The original blocking line reader retried EINTR and waited for a newline instead of returning to the shutdown loop.')
code('FAIL: worker still running 2 seconds after SIGTERM\n      with partial TCP line')
p('The worker now uses receive_command with MSG_DONTWAIT and retains incomplete bytes across poll iterations. Timers and cleanup can proceed even when a message is incomplete. The repeat test produced the following result:')
code('PASS: worker exited after SIGTERM in 0.002 s')
story.append(PageBreak())
h('6. Who owns what')
p('Team 1 is registered with six members. Implementation and documentation were prepared with AI assistance; Azizbek configured the environment, ran Ubuntu and VM tests, and handled the repository and submission. The proposed assignments and leader below are not approved and must reflect actual contributions.')
table([['Component','Proposed owner'],['Protocol and client','Azizbek Qahramonov'],['Scheduler and policy','Azizbek Qahramonov'],['Worker and limits','Azizbek Qahramonov'],['Durability and recovery','Azizbek Qahramonov'],['Operations and report','Azizbek Qahramonov'],['Testing and load','Azizbek Qahramonov']],[265,225])
p('Proposed team leader: Azizbek Qahramonov. This ownership table matches the provisional README.md.')
p('<b>Verification evidence</b> (independent reproduction of the published rows, not the instructor script):')
table([['Rows','Result'],['1–3: build, submit, status, output, exit codes','PASS'],['4–5: timeout and cancellation','PASS'],['6–8: K limit, eight clients, silent client','PASS'],['9–11: unknown ID, zombies, descriptor stability','PASS'],['12–13: SIGTERM, restart, crash recovery','PASS']],[390,100])
code('13/13 passed\nFD counts: server 6 -> 6; worker 4 -> 4')
p('The original header was compared byte-for-byte with the supplied file. Team 1 also passed all 13 independent tests on the Ubuntu host. Repository: <link href="https://github.com/aziz-kakhramonov/OS-Job-Runner-Team1">OS-Job-Runner-Team1 (GitHub)</link>. Interview booking and final ownership remain unconfirmed.','SmallOS')
p('<b>Distributed verification (15 December 2026)</b>')
code('T1-1 DONE 0 | Hello from Team 1 / os-worker\nT1-2 KILLED TIMEOUT\nT1-3 CANCELLED\nT1-4 DONE 0 | Recovery-B / os-worker\nT1-5 DONE 0 | Recovery-C / os-worker\nT1-6 DONE 0 | Recovery successful')
p('The journal records T1-4 returning to QUEUED and later DONE. Re-fetch of the pre-crash output T1-1 and immediate post-restart status outputs were not captured in the supplied transcript.','SmallOS')
def footer(c,doc):
 c.setStrokeColor(colors.HexColor('#cbd5df'));c.line(52,42,542,42);c.setFont('Helvetica',8);c.setFillColor(muted);c.drawString(52,28,'SOC 3010  |  Distributed Job Runner');c.drawRightString(542,28,f'{doc.page}')
SimpleDocTemplate(str(out),pagesize=(595.28,841.89),rightMargin=52,leftMargin=52,topMargin=42,bottomMargin=55,title='Distributed Job Runner - Development Report').build(story,onFirstPage=footer,onLaterPages=footer)
