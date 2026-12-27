| Spin Dash for Sonic 1.
|
| Works like the one in Sonic 2: duck, press a jump button to rev up, let go of down to launch. The
| frames of Sonic, the dust and the rev-up sound are Sonic 2's own; the patch step (spindash.py) copies
| them from Sonic 2's part of the same image into the area behind this code.
|
| build_spindash.sh assembles it for $290000. The result is kept in spindash.bin, so this is only needed after
| changes.

        .text
| ------------------------------------------------------------ Sonic 1's object layout
        .equ    flags, 0x01
        .equ    tile, 0x02
        .equ    layouts, 0x04
        .equ    xpos, 0x08
        .equ    ypos, 0x0C
        .equ    yspeed, 0x12
        .equ    groundspeed, 0x14
        .equ    halfheight, 0x16
        .equ    halfwidth, 0x17
        .equ    priority, 0x18
        .equ    showwidth, 0x19
        .equ    frame, 0x1A
        .equ    animstep, 0x1B
        .equ    anim, 0x1C
        .equ    animtime, 0x1E
        .equ    status, 0x22
        .equ    routine, 0x24
        .equ    dashmode, 0x39          | 1: revving up
        .equ    dashtimer, 0x3A         | 2: charge; before that, for how long Sonic has been ducking
        .equ    LOOKWAIT, 30            | frames before the screen scrolls down (Sonic 2: 120)
        .equ    REV, 9                  | animation number while revving, as in Sonic 2
        .equ    ROLL, 2
        .equ    DUCK, 8
| variables
        .equ    player, 0xFFFFD000
        .equ    dustslot, 0xFFFFD380    | object slot $0E: not used by the game
        .equ    sfxram, 0xFFFFD3C2      | slot $0F, first byte stays 0: not used by the game either
        .equ    keys, 0xFFFFF602
        .equ    shownframe, 0xFFFFF766
        .equ    sendframe, 0xFFFFF767
        .equ    framebuffer, 0xFFFFC800
        .equ    lookpos, 0xFFFFF73E
        .equ    heldflag, 0xFFFFF7C8
        .equ    edgegoal, 0xFFFFF726            | where the camera's lower edge is going to be
        .equ    edgenow, 0xFFFFF72E             | where it is
        .equ    demo, 0xFFFFFF60                | the demos have to run exactly as they were recorded
| routines and data of Sonic 1
        .equ    playsound, 0x201358
        .equ    showobject, 0x20D5C0
        .equ    applyspeed, 0x20D59A
        .equ    steer, 0x212E6C
        .equ    edgecheck, 0x2132C0
        .equ    startroll, 0x213340
        .equ    startjump, 0x2133A6
        .equ    slopespeed, 0x213490
        .equ    slopeslip, 0x213502
        .equ    looptiles, 0x2138D2
        .equ    animate, 0x213980
        .equ    loadframe, 0x213BFA
        .equ    floorcheck, 0x2145AA
        .equ    touchcheck, 0x21ADA0
        .equ    soniclayouts, 0x2211E2
        .equ    SFX_REV, 0xAB           | a sound number Sonic 1 never uses; its data is built in sfxram
        .equ    SFX_GO, 0xBC
        .equ    DUSTACT, 5              | an object number Sonic 1 never uses
| data copied from Sonic 2 by the patch step
        .equ    dashart, 0x291000       | 6 frames of 16 patterns
        .equ    dustart, 0x291C00       | 74 patterns
        .equ    sfxdata, 0x292540       | 60 bytes

| fields of the dust object
        .equ    dustreq, 0x30           | frame to load + 1
        .equ    revage, 0x32            | time since the last rev

| ------------------------------------------------------------ entry points for the patches
        jmp     newwalk(pc)             | 290000  replaces the start of what Sonic does on the ground
        jmp     newtail(pc)             | 290004  replaces the end of what he does in every frame
        jmp     vinthook(pc)            | 290008  called where Sonic's patterns go to VRAM
        jmp     dust(pc)                | 29000C  object 5
        jmp     lowest(pc)              | 290010  where Sonic dies: how far down may he go?
        jmp     edgespeed(pc)           | 290014  how fast the camera's lower edge moves down
        jmp     lookdown(pc)            | 290018  ducking scrolls the screen
        jmp     cameraslow(pc)          | 29001C  does the camera follow slowly?
        jmp     stoppush(pc)            | 290020  Sonic no longer pushes something
        jmp     boxsolid(pc)            | 290024  does an item box stop Sonic?

| ------------------------------------------------------------ walking, with one more check in front
newwalk:
        bsr     dashcheck
        jsr     startjump.l
        jsr     slopespeed.l
        jsr     steer.l
        jsr     startroll.l
        jsr     edgecheck.l
        jsr     applyspeed.l
        jsr     floorcheck.l
        jsr     slopeslip.l
        rts

dashcheck:
        tst.b   dashmode(a0)
        bne     revving
        cmpi.b  #DUCK,anim(a0)
        bne     1f
        move.b  (keys+1).w,d0
        andi.b  #0x70,d0                | a, b or c just pressed
        bne     start
        rts
1:      clr.w   dashtimer(a0)
        rts
start:
        move.b  #REV,anim(a0)
        move.b  #1,dashmode(a0)
        clr.w   dashtimer(a0)
        move.b  #0xFF,animstep(a0)
        lea     sfxdata.l,a1            | sound data goes to RAM because its pitch changes
        lea     (sfxram).w,a2
        moveq   #60/4-1,d0
1:      move.l  (a1)+,(a2)+
        dbra    d0,1b
        move.w  #SFX_REV,d0
        jsr     playsound.l
        lea     (dustslot).w,a1
        moveq   #0,d0
        moveq   #0x40/4-1,d1
1:      move.l  d0,(a1)+
        dbra    d1,1b
        move.b  #DUSTACT,(dustslot).w
        bra     skipwalk

revving:
        cmpi.b  #REV,anim(a0)
        beq     1f
        clr.b   dashmode(a0)            | something else happened to Sonic
        clr.w   dashtimer(a0)
        rts
1:      move.b  (keys).w,d0
        btst    #1,d0
        bne     charge
        | launch
        move.b  #14,halfheight(a0)
        move.b  #7,halfwidth(a0)
        move.b  #ROLL,anim(a0)
        addq.w  #5,ypos(a0)
        clr.b   dashmode(a0)
        moveq   #0,d0
        move.b  dashtimer(a0),d0
        add.w   d0,d0
        move.w  speeds(pc,d0.w),d0
        btst    #0,status(a0)
        beq     1f
        neg.w   d0
1:      move.w  d0,groundspeed(a0)
        bset    #2,status(a0)           | ball
        move.w  #SFX_GO,d0
        jsr     playsound.l
        bra     skipwalk
speeds: dc.w    0x800,0x880,0x900,0x980,0xA00,0xA80,0xB00,0xB80,0xC00

charge:
        move.w  dashtimer(a0),d0
        beq     1f
        lsr.w   #5,d0
        sub.w   d0,dashtimer(a0)
        bcc     1f
        clr.w   dashtimer(a0)
1:      addq.w  #1,(dustslot+revage).w
        move.b  (keys+1).w,d0
        andi.b  #0x70,d0
        beq     skipwalk
        cmpi.w  #60,(dustslot+revage).w
        bcs     2f
        move.b  #-2-1,(sfxram+8).w      | after a pause the pitch starts from the bottom again
2:      clr.w   (dustslot+revage).w
        cmpi.b  #-2+11,(sfxram+8).w   | every rev sounds half a tone higher
        beq     1f
        addq.b  #1,(sfxram+8).w
1:      move.w  #SFX_REV,d0
        jsr     playsound.l
        addi.w  #0x200,dashtimer(a0)
        cmpi.w  #0x800,dashtimer(a0)
        bcs     skipwalk
        move.w  #0x800,dashtimer(a0)

skipwalk:                               | the rest of the walking routine is left out this time
        addq.l  #4,sp
        bsr     lookback
        jsr     edgecheck.l
        jsr     floorcheck.l
        rts

| ------------------------------------------------------------ the camera
| Sonic 1 was not made for speeds like that of a Spin Dash: its camera could lose Sonic, and he died because he had left
| the picture at the bottom.

lookback:                               | the screen returns to its usual place after looking up or down
        cmpi.w  #0x60,(lookpos).w
        beq     2f
        bcc     1f
        addq.w  #4,(lookpos).w
1:      subq.w  #2,(lookpos).w
2:      rts

| Ducking scrolls the screen down, but not at once, so that it stays where it is during a Spin Dash.
lookdown:
        tst.w   (demo).w
        bne     1f
        cmpi.w  #LOOKWAIT,dashtimer(a0)
        bcc     1f
        addq.w  #1,dashtimer(a0)
        bra     lookback
1:      cmpi.w  #8,(lookpos).w
        beq     2f
        subq.w  #2,(lookpos).w
2:      rts

| The camera moves only two pixels a frame while the screen is on its way back from looking down; for a ball that is too
| slow. Result: zero flag set if the camera moves as usual.
cameraslow:
        tst.w   (demo).w
        bne     1f
        btst    #2,(player+status).w
        beq     1f
        cmp.w   d0,d0
        rts
1:      cmpi.w  #0x60,(lookpos).w
        rts

| Below the camera's lower edge Sonic dies. When a level gets deeper, that edge moves down slowly; meanwhile the place where
| it is going to be counts. (As in Sonic 3.) A rolling Sonic also brings the screen back to its usual place, as in Sonic 2.
lowest:
        move.w  (edgenow).w,d0
        tst.w   (demo).w
        bne     2f
        cmp.w   (edgegoal).w,d0
        bge     1f
        move.w  (edgegoal).w,d0
1:      btst    #2,status(a0)
        beq     2f
        btst    #1,status(a0)           | in the air the game does it itself
        bne     2f
        bsr     lookback
2:      addi.w  #0xE0,d0
        rts

| The edge moves down by two pixels a frame, or by eight while Sonic is in the air. Now it is at least as fast as Sonic, so
| that it never stops the camera from following him. d1: the usual two pixels
edgespeed:
        btst    #1,(player+status).w
        beq     1f
        add.w   d1,d1
        add.w   d1,d1
1:      tst.w   (demo).w
        bne     3f
        move.w  (player+yspeed).w,d0
        ble     3f
        lsr.w   #8,d0
        addq.w  #2,d0
        andi.w  #0xFFFE,d0              | the edge is always an even number
        cmp.w   d1,d0
        bls     2f
        move.w  d0,d1
2:      move.w  (edgegoal).w,d0         | but not beyond its goal
        sub.w   (edgenow).w,d0
        cmp.w   d0,d1
        bls     3f
        move.w  d0,d1
3:      rts

| ------------------------------------------------------------ animation and collisions of the player
newtail:
        tst.b   dashmode(a0)
        beq     normal
        cmpi.b  #REV,anim(a0)
        bne     cancel
        move.b  status(a0),d0
        andi.b  #6,d0
        beq     revanim
        clr.b   anim(a0)                | the floor is gone
cancel: clr.b   dashmode(a0)
normal:
        cmpi.l  #dashmap,layouts(a0)
        bne     1f
        move.l  #soniclayouts,layouts(a0)
1:      jsr     animate.l
        tst.b   (heldflag).w
        bmi     2f
        bsr     touch
2:      jsr     looptiles.l
        jmp     loadframe.l

revanim:
        | frames 0 1 0 2 0 3 0 4 0 5, a new one every time
        moveq   #0,d0
        move.b  animstep(a0),d0
        addq.b  #1,d0
        cmpi.b  #10,d0
        bcs     1f
        moveq   #0,d0
1:      move.b  d0,animstep(a0)
        lsr.w   #1,d0
        bcs     2f
        moveq   #-1,d0
2:      addq.w  #1,d0
        lsl.w   #8,d0
        add.w   d0,d0                   | 16 patterns of 32 bytes
        lea     dashart.l,a1
        adda.w  d0,a1
        lea     (framebuffer).w,a2
        moveq   #16*32/16-1,d0
3:      move.l  (a1)+,(a2)+
        move.l  (a1)+,(a2)+
        move.l  (a1)+,(a2)+
        move.l  (a1)+,(a2)+
        dbra    d0,3b
        move.b  #1,(sendframe).w
        move.b  #0xFF,(shownframe).w    | the usual frames have to be loaded again afterwards
        move.b  #0xFF,anim+1(a0)
        move.l  #dashmap,layouts(a0)
        clr.b   frame(a0)
        move.b  status(a0),d0
        andi.b  #1,d0
        andi.b  #0xFC,flags(a0)
        or.b    d0,flags(a0)
        tst.b   (heldflag).w
        bmi     5f
        | enemies are hit as if rolling; moving up a little keeps item boxes from breaking
        move.w  yspeed(a0),-(sp)
        move.b  #ROLL,anim(a0)
        move.w  #-1,yspeed(a0)
        jsr     touchcheck.l
        move.w  (sp)+,d0
        cmpi.b  #2,routine(a0)
        bne     6f
        cmpi.b  #ROLL,anim(a0)
        bne     6f
        move.w  d0,yspeed(a0)
        move.b  #REV,anim(a0)
5:      jmp     looptiles.l
6:      clr.b   dashmode(a0)            | hurt
        move.l  #soniclayouts,layouts(a0)
        jmp     looptiles.l

| ------------------------------------------------------------ item boxes
| When Sonic stops pushing something, Sonic 1 gives him his walking frames, even if he has become a ball meanwhile. Item boxes
| then do not break, and enemies hurt him. Sonic 2 leaves a ball alone. a1: Sonic
stoppush:
        tst.w   (demo).w
        bne     1f
        cmpi.b  #ROLL,anim(a1)
        beq     2f
1:      move.w  #1,anim(a1)
2:      rts

| Item boxes let a ball through, which then breaks them, but not one that moves up. That is meant for jumps from below; here it no
| longer applies to a ball that rolls up a slope. a1: Sonic. Result: zero flag set if the box lets him through.
boxsolid:
        tst.w   (demo).w
        bne     1f
        btst    #1,status(a1)
        beq     2f
1:      tst.w   yspeed(a1)
        bpl     2f
        cmpa.w  #0,a1                   | clears the zero flag
        rts
2:      cmpi.b  #ROLL,anim(a1)
        rts

| The same for breaking them.
touch:
        tst.w   (demo).w
        bne     1f
        move.w  yspeed(a0),d0
        bpl     1f
        move.b  status(a0),d1
        andi.b  #6,d1
        cmpi.b  #4,d1                   | a ball on the ground
        bne     1f
        move.w  d0,-(sp)
        clr.w   yspeed(a0)
        jsr     touchcheck.l
        move.w  (sp)+,d0
        tst.w   yspeed(a0)
        bne     2f                      | he was hurt
        move.w  d0,yspeed(a0)
2:      rts
1:      jmp     touchcheck.l

| ------------------------------------------------------------ the dust behind Sonic
dust:
        lea     (player).w,a2
        tst.b   dashmode(a2)
        beq     dustend
        cmpi.b  #2,routine(a2)
        bne     dustcancel
        cmpi.b  #REV,anim(a2)
        bne     dustcancel
        tst.b   routine(a0)
        bne     1f
        move.b  #2,routine(a0)
        move.l  #dustmap,layouts(a0)
        move.b  #4,flags(a0)
        move.b  #1,priority(a0)
        move.b  #0x20,showwidth(a0)
        move.b  #0xFF,frame(a0)
        clr.b   animtime(a0)
1:      move.w  xpos(a2),xpos(a0)
        move.w  ypos(a2),ypos(a0)
        move.b  status(a2),d0
        andi.b  #1,d0
        andi.b  #0xFC,flags(a0)
        or.b    d0,flags(a0)
        move.w  tile(a2),d0
        andi.w  #0x8000,d0
        ori.w   #0x6C0,d0               | patterns $6C0-$6C5 and $7AA-$7B1 are free in every zone
        move.w  d0,tile(a0)
        subq.b  #1,animtime(a0)
        bpl     2f
        move.b  #1,animtime(a0)
        addq.b  #1,frame(a0)
        cmpi.b  #7,frame(a0)
        bcs     3f
        clr.b   frame(a0)
3:      move.b  frame(a0),d0
        addq.b  #1,d0
        move.b  d0,dustreq(a0)
2:      jmp     showobject.l
dustcancel:                             | Sonic was hurt or carried off while revving
        clr.b   dashmode(a2)
        cmpi.l  #dashmap,layouts(a2)
        bne     dustend
        move.l  #soniclayouts,layouts(a2)
dustend:
        moveq   #0,d0
        moveq   #0x40/4-1,d1
1:      move.l  d0,(a0)+
        dbra    d1,1b
        lea     -0x40(a0),a0
        rts

| ------------------------------------------------------------ vertical interrupt: Sonic's patterns were just sent
vinthook:
        clr.b   (sendframe).w
        tst.b   (dustslot+dustreq).w
        beq     9f
        movem.l d0-d1/a0-a2,-(sp)
        moveq   #0,d0
        move.b  (dustslot+dustreq).w,d0
        clr.b   (dustslot+dustreq).w
        lsl.w   #2,d0
        lea     dustload-4(pc),a2
        adda.w  d0,a2
        lea     (0xC00000).l,a0
        moveq   #0,d1
        move.b  (a2)+,d1                | patterns of the upper part
        beq     2f
        move.l  #0x58000003,4(a0)       | VRAM $D800
        moveq   #0,d0
        move.b  1(a2),d0
        bsr     dustcopy
2:      addq.l  #1,a2
        moveq   #0,d0
        move.b  1(a2),d0
        moveq   #8,d1
        move.l  #0x75400003,4(a0)       | VRAM $F540
        bsr     dustcopy
        movem.l (sp)+,d0-d1/a0-a2
9:      rts
dustcopy:                               | d1 patterns from number d0 on
        lsl.w   #5,d0
        lea     dustart.l,a1
        adda.w  d0,a1
        subq.w  #1,d1
1:      move.l  (a1)+,(a0)
        move.l  (a1)+,(a0)
        move.l  (a1)+,(a0)
        move.l  (a1)+,(a0)
        move.l  (a1)+,(a0)
        move.l  (a1)+,(a0)
        move.l  (a1)+,(a0)
        move.l  (a1)+,(a0)
        dbra    d1,1b
        rts
| ------------------------------------------------------------ tables, at a fixed place so that the translator knows where the code ends
        .org    0x700
        | per frame: number of upper patterns, unused, first upper pattern, first main pattern
dustload:
        dc.b    0,0,0x00,0x00
        dc.b    0,0,0x00,0x08
        dc.b    0,0,0x00,0x10
        dc.b    2,0,0x18,0x1A
        dc.b    4,0,0x22,0x26
        dc.b    6,0,0x2E,0x34
        dc.b    6,0,0x3C,0x42

| ------------------------------------------------------------ sprite layouts in Sonic 1's format
dashmap:
        dc.w    1f-dashmap
1:      dc.b    1
        dc.b    -8,0x0F,0,0,-12
        .even
dustmap:
        dc.w    dm0-dustmap,dm0-dustmap,dm0-dustmap,dm3-dustmap,dm4-dustmap,dm5-dustmap,dm5-dustmap
dm0:     dc.b    1
        dc.b    4,0x0D,0,0xEA,-32
dm3:     dc.b    2
        dc.b    -12,0x01,0,0,-24
        dc.b    4,0x0D,0,0xEA,-32
dm4:     dc.b    2
        dc.b    -12,0x05,0,0,-24
        dc.b    4,0x0D,0,0xEA,-32
dm5:     dc.b    2
        dc.b    -12,0x09,0,0,-32
        dc.b    4,0x0D,0,0xEA,-32
        .even
