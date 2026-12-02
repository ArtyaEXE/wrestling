# Cold start, Doink, Intercontinental championship.
set(frames 36580)
set(input
  300,5,start1 400,5,punch1 500,4,punch1 850,4,punch1
  # First two bouts against Bam Bam and Undertaker.
  1000,6400,punch1,8 1002,6398,spunch1,8 1000,6400,right1
  # Yokozuna, then the fourth, fifth and sixth ladder slots.
  7400,3790,skick1,8 7402,3788,spunch1,8 7400,3790,right1
  11190,2194,spunch1,6 11192,2192,skick1,6 11190,2194,left1
  13384,2270,skick1,5 13385,2269,skick1,5 13384,2270,right1
  15654,1705,spunch1,6 15656,1703,skick1,6 15654,1705,left1
  17359,2775,punch1,5 17360,2774,spunch1,5 17359,2775,left1
  20134,3909,punch1,8 20136,3907,spunch1,8 20134,3909,right1
  24043,2709,punch1,8 24045,2707,spunch1,8 24043,2709,right1
  # Final handicap match, both rounds. Only P1 supplies input.
  26752,260,spunch1,4 26753,259,skick1,4 26752,260,right1
  27012,260,spunch1,5 27013,259,skick1,5 27012,260,up1+right1
  27272,260,punch1,8 27274,258,spunch1,8 27272,260,right1
  27532,260,punch1,8 27534,258,spunch1,8 27532,260,down1+right1
  27792,260,down1,4 27793,259,skick1,4 27792,260,left1
  28052,260,spunch1,5 28053,259,skick1,5 28052,260,up1+left1
  28312,260,spunch1,5 28313,259,skick1,5 28312,260,up1+left1
  28572,260,spunch1,4 28573,259,skick1,4 28572,260,right1
  28832,260,spunch1,4 28833,259,skick1,4 28832,260,right1
  29092,260,down1,4 29093,259,skick1,4 29092,260,right1
  29352,260,spunch1,4 29353,259,skick1,4 29352,260,right1
  29612,260,spunch1,5 29613,259,skick1,5 29612,260,up1+left1
  29872,260,kick1,5 29873,259,skick1,5 29872,260,left1
  30132,260,punch1,8 30134,258,spunch1,8 30132,260,left1
  30392,260,spunch1,5 30393,259,skick1,5 30392,260,up1+right1
  30652,260,punch1,8 30654,258,spunch1,8 30652,260,right1
)
set(extra_watches --watch BAKMODS --watch mess_objid)
set(events
  "index1 frame 401 = 0xFFFF0006"
  "match_winner frame 3157 = 0x00000001"
  "match_winner frame 7204 = 0x00000001"
  "match_winner frame 11042 = 0x00000001"
  "match_winner frame 15505 = 0x00000001"
  "match_winner frame 19979 = 0x00000001"
  "match_winner frame 26605 = 0x00000001"
  "match_winner frame 30753 = 0x00000001"
  "CURRENT_LADDER frame 558 = 0x011B4400"
  "CURRENT_LADDER frame 3349 = 0x011B4420"
  "CURRENT_LADDER frame 7344 = 0x011B4440"
  "CURRENT_LADDER frame 11184 = 0x011B4460"
  "CURRENT_LADDER frame 15648 = 0x011B4480"
  "CURRENT_LADDER frame 20128 = 0x011B44A0"
  "CURRENT_LADDER frame 26746 = 0x011B44C0"
  "GAMSTATE frame 30880 = 0x00000006"
  "BAKMODS frame 31474 = 0xFF96CBF0"  # Enter initials
  "BAKMODS frame 33298 = 0xFF96A450"  # Intercontinental scores
  "mess_objid frame 33675 = 0x08D00701"  # First credit line
  "GAMSTATE frame 36347 = 0x00000007"
  "GAMSTATE frame 36578 = 0x00000001"
)
