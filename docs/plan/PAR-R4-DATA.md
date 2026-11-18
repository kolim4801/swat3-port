# §1.4 appendix B — text, scripts, catalogs and media

[Feature inventory and test definitions](MASTER-PLAN.md#14-feature-inventory-parity-source-of-truth) · [MENU.DAT index](PAR-R4-MENU.md)

Source is the owner's GOG GOTY install (installer 2.0.0.32, game 2.1.0.0).
`Swatdata.res`, the loose campaign and MP chat tables, ReadMe, version
and all AVIs matched the installed SHA-256 manifest. Global DAT paths below
are under `SWATDATA/Data/Global/` in that archive, with `strings.dat` at its
root. DAT locators are 1-based physical source lines. Tables retain
identifiers and locators for interoperability. Dialog, manual text,
coordinates, opcodes, and media remain in the owner copy.

## CON files

85 members under `SWATDATA/ConFiles/` plus root `lmsdebrief.con`, for 86
total. Controls and bindings count active `promptctrl` and `mapkey`
directives respectively. See the [CON format notes](../formats/shell-con.md)
for the reader. The two scripts `Console.con` and `Pcontrol.con`
form the boot/default-binding path. `Keymap_*.con` are prompts, with zero
`mapkey` directives of their own. Prompt IDs can repeat across files,
e.g. the progress and text editors share one.
Legacy WON files are indexed with their local-equivalent or service-scope
test. The editor/debug entries retain an original reachability test.

| File | Prompt ID | Controls | Bindings | Phase | Status | Test | PAR |
|---|---|---:|---:|---|---|---|---|
| `Console.con` | — | 0 | 0 | L3/L6 | Partial | Input | R5c, D17/D18 |
| `Deathmatch.con` | `Deathmatch` | 95 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `Keymap_misc.con` | `Keymap_misc` | 46 | 0 | L3/L6 | Partial | Input | R5c, D17/D18 |
| `Keymap_move.con` | `Keymap_move` | 34 | 0 | L3/L6 | Partial | Input | R5c, D17/D18 |
| `Keymap_weapons.con` | `Keymap_weapons` | 44 | 0 | L3/L6 | Partial | Input | R5c, D17/D18 |
| `LanConnect.con` | `LanConnect` | 4 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `LanLobby.con` | `LanLobby` | 22 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `LanLogin.con` | `LanLogin` | 7 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `LanOpsGear.con` | `LanOpsGear` | 37 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `LanOpsGear2.con` | `LanOpsGear2` | 71 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `LanOpsMap.con` | `LanOpsMap` | 45 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `LanOpsOps.con` | `LanOpsOps` | 137 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `LanPassword.con` | `LanPassword` | 3 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `MCLogin.con` | `MCLogin` | 7 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `MCOpsGear.con` | `MCOpsGear` | 30 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `MCOpsGear2.con` | `MCOpsGear2` | 62 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `MCOpsMap.con` | `MCOpsMap` | 35 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `MCOpsOps.con` | `MCOpsOps` | 115 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `NewCareer.con` | `NewCareer` | 5 | 0 | L3/L6 | Open | Career | D8 |
| `Options.con` | `Options` | 46 | 0 | L3/L6 | Partial | Options | D17/D18, P6 |
| `Pcontrol.con` | — | 0 | 81 | L3/L6 | Partial | Input | R5c, D17/D18 |
| `RestoreCareer.con` | `RestoreCareer` | 5 | 0 | L3/L6 | Open | Career | D8 |
| `careerdebrief.con` | `careerdebrief` | 57 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `careerdebrief_e1.con` | `careerdebrief_e1` | 67 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `careerdebrief_e2.con` | `careerdebrief_e2` | 66 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `careerdebrief_sp.con` | `careerdebrief_sp` | 51 | 0 | L3/L6 | Open | Career | D8 |
| `careerdebrief_sp_e1.con` | `careerdebrief_sp_e1` | 60 | 0 | L3/L6 | Open | Career | D8 |
| `careerdebrief_sp_e2.con` | `careerdebrief_sp_e2` | 60 | 0 | L3/L6 | Open | Career | D8 |
| `careerdebrief_sp_squad.con` | `careerdebrief_sp_squad` | 44 | 0 | L3/L6 | Open | Career | D8 |
| `careerdebrief_squad.con` | `careerdebrief_squad` | 51 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `careerlost.con` | `careerlost` | 2 | 0 | L3/L6 | Open | Career | D8 |
| `careerwon.con` | `careerwon` | 1 | 0 | L3/L6 | Open | Career | D8 |
| `confdelofficer.con` | `confdelofficer` | 3 | 0 | L3/L6 | Open | Roster | H2/D7 |
| `coopdebrief.con` | `coopdebrief` | 58 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `coopdebrief_e1.con` | `coopdebrief_e1` | 61 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `coopdebrief_e2.con` | `coopdebrief_e2` | 61 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `createcustom.con` | `CreateCustom` | 9 | 0 | L3/L6 | Open | Shell | R5c, D16/H7 |
| `custom_chat1.con` | `custom_chat1` | 94 | 0 | L5/L6 | Open | Chat | M4 |
| `custom_chat2.con` | `custom_chat2` | 49 | 0 | L5/L6 | Open | Chat | M4 |
| `custom_chat3.con` | `custom_chat3` | 94 | 0 | L5/L6 | Open | Chat | M4 |
| `deathmatchdebrief.con` | `deathmatchdebrief` | 59 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `debug.con` | — | 0 | 8 | L3/L6 | Reference | Tools | D26 |
| `edit_button_props.con` | `edit_button_props` | 19 | 0 | L3/L6 | Reference | Tools | D26 |
| `edit_confexit.con` | `edit_confexit` | 5 | 0 | L3/L6 | Reference | Tools | D26 |
| `edit_container_props.con` | `edit_container_props` | 7 | 0 | L3/L6 | Reference | Tools | D26 |
| `edit_edittext_props.con` | `edit_edittext_props` | 7 | 0 | L3/L6 | Reference | Tools | D26 |
| `edit_newctrl.con` | `edit_newctrl` | 11 | 0 | L3/L6 | Reference | Tools | D26 |
| `edit_progress_props.con` | `edit_text_props` | 9 | 0 | L3/L6 | Reference | Tools | D26 |
| `edit_pulldownmenu_props.con` | `edit_pulldownmenu_props` | 11 | 0 | L3/L6 | Reference | Tools | D26 |
| `edit_semaphorebutton_props.con` | `edit_semaphorebutton_props` | 9 | 0 | L3/L6 | Reference | Tools | D26 |
| `edit_sprite_props.con` | `edit_sprite_props` | 14 | 0 | L3/L6 | Reference | Tools | D26 |
| `edit_text_props.con` | `edit_text_props` | 15 | 0 | L3/L6 | Reference | Tools | D26 |
| `edit_textbutton_props.con` | `edit_textbutton_props` | 9 | 0 | L3/L6 | Reference | Tools | D26 |
| `edit_togglebutton_props.con` | `edit_togglebutton_props` | 7 | 0 | L3/L6 | Reference | Tools | D26 |
| `editofficer.con` | `editofficer` | 12 | 0 | L3/L6 | Open | Roster | H2/D7 |
| `gameinfo.con` | `GameInfo` | 5 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `lancareer.con` | `lancareer` | 18 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `lancreatecareer.con` | `LanCreateCareer` | 7 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `lancreategame.con` | `LanCreateGame` | 10 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `lanopschat.con` | `LanOpsChat` | 31 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `lmsdebrief.con` | `lmsdebrief` | 57 | 0 | L5/L6 | Open | MP rules | M6 |
| `mp_loading.con` | `MP_Loading` | 71 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `newofficer.con` | `newofficer` | 12 | 0 | L3/L6 | Open | Roster | H2/D7 |
| `teamdeathmatchdebrief.con` | `teamdeathmatchdebrief` | 70 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `teamdeathmatchdebrief1.con` | `teamdeathmatchdebrief1` | 37 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `teamdeathmatchdebrief2.con` | `teamdeathmatchdebrief2` | 38 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `woncallup.con` | `woncallup` | 17 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `woncareer.con` | `woncareer` | 18 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `wonchathost.con` | `wonchathost` | 22 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `wonchatplayer.con` | `wonchatplayer` | 22 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `wonchatstatus.con` | `WONChatStatus` | 4 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `wonchgpassstatus.con` | `WONChgPassStatus` | 4 | 0 | L5/L6 | D-005 | Scope | M1..M4 |
| `woncomm.con` | `woncomm` | 10 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `woncreatecareer.con` | `LanCreateCareer` | 7 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `woncreategame.con` | `woncreategame` | 10 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `woncreategamestatus.con` | `WONCreateGameStatus` | 4 | 0 | L5/L6 | D-005 | Scope | M1..M4 |
| `woncreaterm.con` | `woncreaterm` | 5 | 0 | L5/L6 | D-005 | Scope | M1..M4 |
| `wondownload.con` | `WONDownload` | 4 | 0 | L5/L6 | D-005 | Scope | M1..M4 |
| `wonhq.con` | `wonhq` | 13 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `wonjoingamestatus.con` | `WONJoinGameStatus` | 4 | 0 | L5/L6 | D-005 | Scope | M1..M4 |
| `wonlogin.con` | `wonlogin` | 7 | 0 | L5/L6 | D-005 | Scope | M1..M4 |
| `wonloginstatus.con` | `WONLoginStatus` | 4 | 0 | L5/L6 | D-005 | Scope | M1..M4 |
| `wonofficer.con` | `wonofficer` | 12 | 0 | L5/L6 | Open | MP shell | M1..M4 |
| `wonpassword.con` | `wonpassword` | 6 | 0 | L5/L6 | D-005 | Scope | M1..M4 |
| `wonpickserver.con` | `WONPickServer` | 5 | 0 | L5/L6 | D-005 | Scope | M1..M4 |
| `wonroompassword.con` | `wonroompassword` | 3 | 0 | L5/L6 | D-005 | Scope | M1..M4 |

## Text tables

`MenuStrings.dat` has 607 multiline sections and 501 single-line labels.
The multiline scan retains seven bracket-prefixed prose lines inside
their containing section and closes only at a standalone, case-insensitive
`[End]`. See the [string and credits format notes](../formats/shell-text-dat.md)
for the readers.
`strings.dat` has 1,114 single-line records and 1,113 case-insensitive keys.
`Loading_default` occurs at lines 262 and 284 with the same value. The
reader test must preserve deterministic resolution and the original missing-key
behavior. The table lists string records by line, with values read from the
owner's copy at test time.

### MenuStrings multiline sections

| Lines | Section | Phase | Status | Test | PAR |
|---|---|---|---|---|---|
| 25–28 | `MissionInfoA` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 32–35 | `MissionInfoB` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 39–43 | `MissionInfoC` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 47–50 | `MissionInfoD` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 54–59 | `MissionInfoF` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 63–66 | `MissionInfoG` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 71–78 | `MissionInfoI` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 83–86 | `MissionInfoL` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 91–94 | `MissionInfoM` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 99–105 | `MissionInfoN` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 110–112 | `MissionInfoO` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 117–119 | `MissionInfoP` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 123–125 | `MissionInfoR` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 129–135 | `MissionInfoS` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 139–143 | `MissionInfoX` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 146–151 | `MissionInfoY` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 154–156 | `MissionInfoW` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 159–161 | `CareerRecapNone` | L3/L6 | Open | Career | R5c, D8 |
| 165–167 | `CareerRecapA` | L3/L6 | Open | Career | R5c, D8 |
| 171–173 | `CareerRecapB` | L3/L6 | Open | Career | R5c, D8 |
| 177–180 | `CareerRecapC` | L3/L6 | Open | Career | R5c, D8 |
| 184–186 | `CareerRecapD` | L3/L6 | Open | Career | R5c, D8 |
| 190–192 | `CareerRecapF` | L3/L6 | Open | Career | R5c, D8 |
| 196–198 | `CareerRecapG` | L3/L6 | Open | Career | R5c, D8 |
| 203–205 | `CareerRecapI` | L3/L6 | Open | Career | R5c, D8 |
| 210–212 | `CareerRecapL` | L3/L6 | Open | Career | R5c, D8 |
| 217–220 | `CareerRecapM` | L3/L6 | Open | Career | R5c, D8 |
| 225–227 | `CareerRecapN` | L3/L6 | Open | Career | R5c, D8 |
| 232–234 | `CareerRecapO` | L3/L6 | Open | Career | R5c, D8 |
| 239–241 | `CareerRecapP` | L3/L6 | Open | Career | R5c, D8 |
| 245–247 | `CareerRecapR` | L3/L6 | Open | Career | R5c, D8 |
| 252–254 | `CareerRecapS` | L3/L6 | Open | Career | R5c, D8 |
| 258–260 | `CareerRecapX` | L3/L6 | Open | Career | R5c, D8 |
| 263–265 | `CareerRecapY` | L3/L6 | Open | Career | R5c, D8 |
| 351–359 | `ARDesc` | L3/L6 | Open | Text | R5c, D25 |
| 361–364 | `ARPLDesc` | L3/L6 | Open | Text | R5c, D25 |
| 366–369 | `ARSLDesc` | L3/L6 | Open | Text | R5c, D25 |
| 371–376 | `MP-5Desc` | L3/L6 | Open | Text | R5c, D25 |
| 381–384 | `MP-5PLDesc` | L3/L6 | Open | Text | R5c, D25 |
| 387–390 | `MP-5SLDesc` | L3/L6 | Open | Text | R5c, D25 |
| 394–399 | `MP-5SDesc` | L3/L6 | Open | Text | R5c, D25 |
| 402–405 | `MP-5SPLDesc` | L3/L6 | Open | Text | R5c, D25 |
| 409–412 | `MP-5SSLDesc` | L3/L6 | Open | Text | R5c, D25 |
| 414–418 | `BenelliDesc` | L3/L6 | Open | Text | R5c, D25 |
| 421–424 | `BenPLDesc` | L3/L6 | Open | Text | R5c, D25 |
| 428–431 | `BenSLDesc` | L3/L6 | Open | Text | R5c, D25 |
| 433–439 | `1911Desc` | L3/L6 | Open | Text | R5c, D25 |
| 443–446 | `1911PLDesc` | L3/L6 | Open | Text | R5c, D25 |
| 450–453 | `1911SLDesc` | L3/L6 | Open | Text | R5c, D25 |
| 457–461 | `FlashbangDesc` | L3/L6 | Open | Text | R5c, D25 |
| 463–466 | `CSDesc` | L3/L6 | Open | Text | R5c, D25 |
| 470–473 | `C2Desc` | L3/L6 | Open | Text | R5c, D25 |
| 477–480 | `ChemlightDesc` | L3/L6 | Open | Text | R5c, D25 |
| 482–485 | `ToolDesc` | L3/L6 | Open | Text | R5c, D25 |
| 487–490 | `HandcuffDesc` | L3/L6 | Open | Text | R5c, D25 |
| 493–536 | `HelmetDesc` | L3/L6 | Open | Text | R5c, D25 |
| 539–544 | `VestDesc` | L3/L6 | Open | Text | R5c, D25 |
| 546–553 | `OptiDesc` | L3/L6 | Open | Text | R5c, D25 |
| 555–558 | `BalacalavaDesc` | L3/L6 | Open | Text | R5c, D25 |
| 560–563 | `ShoeDesc` | L3/L6 | Open | Text | R5c, D25 |
| 565–568 | `HolsterDesc` | L3/L6 | Open | Text | R5c, D25 |
| 858–862 | `EducationHistoryText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 867–869 | `EducationStructureText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 874–876 | `EducationForceText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 880–883 | `EducationDeadlyForceText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 886–888 | `EducationCommendationsText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 891–893 | `EducationMedalOfValorText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 897–899 | `EducationPoliceMedalText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 903–905 | `EducationPoliceStarText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 909–911 | `EducationPoliceCommissionText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 915–917 | `EducationIncidentText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 920–925 | `EducationBarricadeText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 928–931 | `EducationHostageText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 934–940 | `EducationHighRiskText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 943–945 | `EducationDignitaryText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 948–952 | `EducationRapidDeploymentText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 964–966 | `EducationStealthText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 968–970 | `EducationStealthMovementText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 973–975 | `EducationRoomClearingText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 978–980 | `EducationTwoManOpenDoorText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 987–989 | `EducationFourManOpenDoorText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 994–996 | `EducationFourManClosedDoorEntryText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1001–1003 | `EducationHallwaysText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1005–1007 | `EducationStealthToBreachText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1010–1012 | `EducationStealthToContactText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1015–1017 | `EducationFlashlightsText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1021–1023 | `EducationDynamicText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1025–1027 | `EducationDynamicMovementText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1031–1033 | `EducationPOEText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1039–1041 | `EducationEntryText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1046–1049 | `EducationDynamicRoomClearingText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1052–1054 | `EducationTwoManDoorEntryText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1058–1060 | `EducationTwoManClosedDoorEntryText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1065–1067 | `EducationFlashlightsDynamicText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1071–1073 | `EducationStairwellsText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1079–1081 | `EducationSlicingThePieText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1084–1086 | `EducationLeaningText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1090–1092 | `EducationCrouchingText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1114–1116 | `EducationEscalationText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1119–1121 | `EducationIncidentFundamentalsText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1125–1130 | `EducationSuspectApprehensionText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1136–1140 | `EducationComplianceText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1145–1147 | `EducationRestraintText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1153–1155 | `EducationLessThanLethalText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1159–1162 | `EducationM4Text` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1165–1167 | `EducationCSText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1172–1174 | `EducationEvacuationText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1177–1180 | `EducationFirearmsText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1184–1186 | `EducationTacticalReloadText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1188–1190 | `EducationSpeedReloadText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1192–1194 | `EducationAmmoTypeText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1198–1200 | `EducationMuzzleControlText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1204–1206 | `EducationTacticalAidsText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1211–1214 | `EducationNFDText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1217–1219 | `EducationC2Text` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1222–1224 | `EducationCSTAText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1230–1233 | `EducationGlowStickText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1238–1240 | `EducationToolKitText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1244–1246 | `EducationCommunicationText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1250–1255 | `EducationCommandsText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1260–1262 | `EducationInformationText` | L3/L6 | Open | Education | R5c, D19/D22 |
| 1276–1278 | `Career_CrimeInfoA` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1285–1287 | `EventTime_1A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1289–1291 | `Event_desc_1A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1293–1295 | `EventAction_1A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1298–1300 | `EventTime_2A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1302–1304 | `Event_desc_2A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1307–1309 | `EventAction_2A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1313–1315 | `EventTime_3A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1317–1319 | `Event_desc_3A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1322–1324 | `EventAction_3A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1332–1334 | `DemandTime_1A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1336–1338 | `Demand_1A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1340–1342 | `DemandDeadline_1A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1344–1346 | `DemandAction_1A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1353–1355 | `Witness_Name_1A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1357–1359 | `Witness_relation_1A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1361–1363 | `Witness_info_1A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1368–1370 | `Witness_Name_2A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1372–1374 | `Witness_relation_2A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1376–1378 | `Witness_info_2A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1383–1385 | `Witness_Name_3A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1387–1389 | `Witness_relation_3A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1391–1393 | `Witness_info_3A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1400–1402 | `Career_Weapons_1A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1409–1411 | `Career_Suspects_1A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1421–1423 | `Career_LocationTarget_1A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1428–1430 | `Objective_1A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1432–1434 | `Objective_2A` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1446–1448 | `Career_CrimeInfoB` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1453–1455 | `EventTime_1B` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1458–1460 | `Event_desc_1B` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1463–1465 | `EventAction_1B` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1470–1472 | `EventTime_2B` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1475–1477 | `Event_desc_2B` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1480–1482 | `EventAction_2B` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1487–1489 | `EventTime_3B` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1491–1493 | `Event_desc_3B` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1496–1498 | `EventAction_3B` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1505–1507 | `DemandTime_1B` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1509–1511 | `Demand_1B` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1513–1515 | `DemandDeadline_1B` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1517–1519 | `DemandAction_1B` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1530–1532 | `Career_Weapons_1B` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1540–1544 | `Career_Suspects_1B` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1553–1556 | `Career_LocationTarget_1B` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1563–1565 | `Objective_1B` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1568–1570 | `Objective_2B` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1573–1575 | `Objective_3B` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1588–1590 | `Career_CrimeInfoC` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1596–1598 | `EventTime_1C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1601–1603 | `Event_desc_1C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1606–1608 | `EventAction_1C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1611–1613 | `EventTime_2C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1616–1618 | `Event_desc_2C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1622–1624 | `EventAction_2C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1627–1629 | `EventTime_3C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1632–1634 | `Event_desc_3C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1637–1639 | `EventAction_3C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1642–1644 | `EventTime_4C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1647–1649 | `Event_desc_4C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1652–1654 | `EventAction_4C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1657–1659 | `EventTime_5C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1662–1664 | `Event_desc_5C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1668–1670 | `EventAction_5C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1674–1676 | `EventTime_6C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1679–1681 | `Event_desc_6C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1684–1686 | `EventAction_6C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1691–1693 | `EventTime_7C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1696–1698 | `Event_desc_7C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1702–1704 | `EventAction_7C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1711–1713 | `DemandTime_1C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1716–1718 | `Demand_1C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1721–1723 | `DemandDeadline_1C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1727–1729 | `DemandAction_1C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1738–1740 | `Witness_Name_1C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1742–1744 | `Witness_relation_1C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1747–1749 | `Witness_info_1C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1753–1755 | `Witness_Name_2C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1758–1760 | `Witness_relation_2C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1762–1764 | `Witness_info_2C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1772–1774 | `Career_Weapons_1C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1782–1784 | `Career_Suspects_1C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1788–1790 | `Career_Hostages_1C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1792–1794 | `Career_Hostages_2C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1796–1798 | `Career_Hostages_3C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1801–1803 | `Career_Hostages_4C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1810–1812 | `Career_LocationTarget_1C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1819–1821 | `Objective_1C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1823–1825 | `Objective_2C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1827–1829 | `Objective_3C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1832–1834 | `Objective_4C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1836–1838 | `Objective_5C` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1848–1850 | `Career_CrimeInfoD` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1855–1857 | `EventTime_1D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1859–1861 | `Event_desc_1D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1863–1865 | `EventAction_1D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1870–1872 | `EventTime_2D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1874–1876 | `Event_desc_2D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1879–1881 | `EventAction_2D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1885–1887 | `EventTime_3D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1890–1892 | `Event_desc_3D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1895–1897 | `EventAction_3D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1903–1905 | `DemandTime_1D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1907–1909 | `Demand_1D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1911–1913 | `DemandDeadline_1D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1915–1917 | `DemandAction_1D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1925–1927 | `Witness_Name_1D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1929–1931 | `Witness_relation_1D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1933–1935 | `Witness_info_1D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1943–1945 | `Career_Weapons_1D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1948–1950 | `Career_Weapons_2D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1958–1960 | `Career_Suspects_1D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1968–1970 | `Career_Hostages_1D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1973–1975 | `Career_Hostages_2D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1978–1980 | `Career_Hostages_3D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1983–1985 | `Career_Hostages_4D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 1994–1996 | `Career_LocationTarget_1D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2003–2005 | `Objective_1D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2008–2010 | `Objective_2D` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2023–2025 | `Career_CrimeInfoF` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2031–2033 | `EventTime_1F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2035–2037 | `Event_desc_1F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2040–2042 | `EventAction_1F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2046–2048 | `EventTime_2F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2050–2052 | `Event_desc_2F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2055–2057 | `EventAction_2F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2062–2064 | `EventTime_3F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2067–2069 | `Event_desc_3F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2072–2074 | `EventAction_3F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2078–2080 | `EventTime_4F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2084–2086 | `Event_desc_4F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2089–2091 | `EventAction_4F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2095–2097 | `EventTime_5F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2099–2101 | `Event_desc_5F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2104–2106 | `EventAction_5F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2113–2115 | `DemandTime_1F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2117–2119 | `Demand_1F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2121–2123 | `DemandDeadline_1F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2125–2127 | `DemandAction_1F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2139–2141 | `Career_Weapons_1F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2149–2151 | `Career_Suspects_1F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2159–2161 | `Career_Hostages_1F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2164–2166 | `Career_Hostages_2F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2170–2172 | `Career_Hostages_3F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2175–2177 | `Career_Hostages_4F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2180–2182 | `Career_Hostages_5F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2192–2194 | `Career_LocationTarget_1F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2202–2204 | `Objective_1F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2207–2209 | `Objective_2F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2211–2213 | `Objective_3F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2216–2218 | `Objective_4F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2223–2225 | `Objective_5F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2229–2231 | `Objective_6F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2234–2236 | `Objective_7F` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2249–2252 | `Career_CrimeInfoG` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2257–2259 | `EventTime_1G` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2261–2263 | `Event_desc_1G` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2265–2267 | `EventAction_1G` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2270–2272 | `EventTime_2G` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2274–2276 | `Event_desc_2G` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2279–2281 | `EventAction_2G` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2286–2288 | `EventTime_3G` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2290–2292 | `Event_desc_3G` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2295–2297 | `EventAction_3G` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2304–2306 | `EventTime_4G` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2308–2310 | `Event_desc_4G` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2313–2315 | `EventAction_4G` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2324–2326 | `DemandTime_1G` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2328–2330 | `Demand_1G` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2332–2334 | `DemandDeadline_1G` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2336–2338 | `DemandAction_1G` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2349–2351 | `Career_Weapons_1G` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2358–2360 | `Career_Suspects_1G` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2367–2369 | `Career_LocationTarget_1G` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2376–2378 | `Objective_1G` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2380–2382 | `Objective_2G` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2384–2386 | `Objective_3G` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2402–2404 | `Career_CrimeInfoM` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2409–2411 | `EventTime_1M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2413–2415 | `Event_desc_1M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2418–2420 | `EventAction_1M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2425–2427 | `EventTime_2M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2430–2432 | `Event_desc_2M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2435–2437 | `EventAction_2M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2443–2445 | `DemandTime_1M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2447–2449 | `Demand_1M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2451–2453 | `DemandDeadline_1M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2455–2457 | `DemandAction_1M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2466–2468 | `Witness_Name_1M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2470–2472 | `Witness_relation_1M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2474–2476 | `Witness_info_1M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2484–2486 | `Career_Weapons_1M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2494–2496 | `Career_Suspects_1M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2498–2500 | `Career_Suspects_2M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2503–2505 | `Career_Suspects_3M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2508–2510 | `Career_Suspects_4M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2518–2521 | `Career_LocationTarget_1M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2529–2531 | `Objective_1M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2533–2535 | `Objective_2M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2537–2539 | `Objective_3M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2541–2543 | `Objective_4M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2545–2547 | `Objective_5M` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2559–2561 | `Career_CrimeInfoL` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2566–2568 | `EventTime_1L` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2570–2572 | `Event_desc_1L` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2574–2576 | `EventAction_1L` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2580–2582 | `EventTime_2L` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2584–2586 | `Event_desc_2L` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2589–2591 | `EventAction_2L` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2596–2598 | `EventTime_3L` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2601–2603 | `Event_desc_3L` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2606–2608 | `EventAction_3L` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2614–2616 | `DemandTime_1L` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2618–2620 | `Demand_1L` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2622–2624 | `DemandDeadline_1L` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2626–2628 | `DemandAction_1L` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2636–2638 | `Witness_Name_1L` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2640–2642 | `Witness_relation_1L` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2644–2646 | `Witness_info_1L` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2653–2655 | `Career_Weapons_1L` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2665–2668 | `Career_Suspects_1L` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2675–2677 | `Career_Hostages_1L` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2690–2692 | `Career_LocationTarget_1L` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2699–2701 | `Objective_1L` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2703–2705 | `Objective_2L` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2707–2709 | `Objective_3L` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2717–2719 | `Career_CrimeInfoI` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2724–2726 | `EventTime_1I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2728–2730 | `Event_desc_1I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2732–2734 | `EventAction_1I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2739–2741 | `EventTime_2I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2743–2745 | `Event_desc_2I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2748–2750 | `EventAction_2I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2754–2756 | `EventTime_3I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2758–2760 | `Event_desc_3I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2763–2765 | `EventAction_3I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2771–2773 | `EventTime_4I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2775–2777 | `Event_desc_4I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2780–2782 | `EventAction_4I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2787–2789 | `EventTime_5I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2791–2793 | `Event_desc_5I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2796–2798 | `EventAction_5I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2804–2806 | `EventTime_6I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2809–2811 | `Event_desc_6I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2814–2816 | `EventAction_6I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2823–2825 | `DemandTime_1I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2827–2829 | `Demand_1I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2831–2833 | `DemandDeadline_1I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2835–2837 | `DemandAction_1I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2846–2848 | `Career_Weapons_1I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2851–2853 | `Career_Weapons_2I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2861–2863 | `Career_Suspects_1I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2866–2868 | `Career_Suspects_2I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2872–2874 | `Career_Suspects_3I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2880–2882 | `Career_Hostages_1I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2886–2888 | `Career_Hostages_2I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2892–2894 | `Career_Hostages_3I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2897–2899 | `Career_Hostages_4I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2902–2904 | `Career_Hostages_5I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2907–2909 | `Career_Hostages_6I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2912–2914 | `Career_Hostages_7I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2917–2919 | `Career_Hostages_8I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2922–2924 | `Career_Hostages_9I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2927–2929 | `Career_Hostages_10I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2932–2934 | `Career_Hostages_11I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2937–2939 | `Career_Hostages_12I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2947–2949 | `Career_LocationTarget_1I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2956–2958 | `Objective_1I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2960–2962 | `Objective_2I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2965–2967 | `Objective_3I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2969–2971 | `Objective_4I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2973–2975 | `Objective_5I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2977–2979 | `Objective_6I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2982–2984 | `Objective_7I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2986–2988 | `Objective_8I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 2991–2993 | `Objective_9I` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3005–3008 | `Career_CrimeInfoN` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3013–3015 | `EventTime_1N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3017–3019 | `Event_desc_1N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3022–3024 | `EventAction_1N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3029–3031 | `EventTime_2N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3033–3035 | `Event_desc_2N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3038–3040 | `EventAction_2N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3045–3047 | `EventTime_3N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3049–3051 | `Event_desc_3N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3054–3056 | `EventAction_3N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3062–3064 | `EventTime_4N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3066–3068 | `Event_desc_4N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3071–3073 | `EventAction_4N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3078–3080 | `EventTime_5N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3083–3085 | `Event_desc_5N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3088–3090 | `EventAction_5N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3098–3100 | `DemandTime_1N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3102–3104 | `Demand_1N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3106–3108 | `DemandDeadline_1N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3110–3112 | `DemandAction_1N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3120–3122 | `Witness_Name_1N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3124–3126 | `Witness_relation_1N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3128–3130 | `Witness_info_1N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3135–3137 | `Witness_Name_2N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3139–3141 | `Witness_relation_2N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3143–3145 | `Witness_info_2N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3154–3156 | `Career_Weapons_1N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3159–3161 | `Career_Weapons_2N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3164–3166 | `Career_Weapons_3N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3175–3177 | `Career_Suspects_1N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3180–3182 | `Career_Suspects_2N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3184–3186 | `Career_Suspects_3N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3189–3191 | `Career_Suspects_4N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3194–3196 | `Career_Suspects_5N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3206–3208 | `Career_Hostages_1N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3211–3213 | `Career_Hostages_2N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3216–3218 | `Career_Hostages_3N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3221–3223 | `Career_Hostages_4N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3226–3228 | `Career_Hostages_5N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3231–3233 | `Career_Hostages_6N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3237–3239 | `Career_Hostages_7N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3249–3251 | `Career_LocationTarget_1N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3258–3260 | `Objective_1N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3263–3265 | `Objective_2N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3268–3270 | `Objective_3N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3273–3275 | `Objective_4N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3279–3281 | `Objective_5N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3285–3287 | `Objective_6N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3291–3293 | `Objective_7N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3296–3298 | `Objective_8N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3301–3303 | `Objective_9N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3306–3308 | `Objective_10N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3311–3313 | `Objective_11N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3317–3319 | `Objective_12N` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3330–3332 | `Career_CrimeInfoR` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3337–3339 | `EventTime_1R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3341–3343 | `Event_desc_1R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3345–3347 | `EventAction_1R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3351–3353 | `EventTime_2R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3355–3357 | `Event_desc_2R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3359–3361 | `EventAction_2R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3364–3366 | `EventTime_3R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3368–3370 | `Event_desc_3R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3373–3375 | `EventAction_3R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3378–3380 | `EventTime_4R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3382–3384 | `Event_desc_4R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3387–3389 | `EventAction_4R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3397–3399 | `Witness_Name_1R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3401–3403 | `Witness_relation_1R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3405–3407 | `Witness_info_1R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3412–3414 | `Witness_Name_2R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3416–3418 | `Witness_relation_2R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3420–3422 | `Witness_info_2R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3430–3432 | `Career_Weapons_1R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3442–3444 | `Career_Suspects_1R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3452–3454 | `Career_LocationTarget_1R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3462–3464 | `Objective_1R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3466–3468 | `Objective_2R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3470–3472 | `Objective_3R` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3483–3485 | `Career_CrimeInfoO` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3490–3492 | `EventTime_1O` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3494–3496 | `Event_desc_1O` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3498–3500 | `EventAction_1O` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3507–3509 | `Career_LocationTarget_1O` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3516–3518 | `Career_Suspects_1O` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3526–3528 | `Objective_1O` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3530–3532 | `Objective_2O` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3535–3537 | `Objective_3O` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3540–3542 | `Objective_4O` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3548–3550 | `Career_CrimeInfoP` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3555–3557 | `EventTime_1P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3559–3561 | `Event_desc_1P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3563–3565 | `EventAction_1P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3570–3572 | `EventTime_2P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3574–3576 | `Event_desc_2P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3578–3580 | `EventAction_2P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3584–3586 | `EventTime_3P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3588–3590 | `Event_desc_3P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3592–3594 | `EventAction_3P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3598–3600 | `EventTime_4P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3602–3604 | `Event_desc_4P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3606–3608 | `EventAction_4P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3613–3615 | `EventTime_5P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3617–3619 | `Event_desc_5P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3621–3623 | `EventAction_5P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3627–3629 | `EventTime_6P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3631–3633 | `Event_desc_6P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3635–3637 | `EventAction_6P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3643–3645 | `EventTime_7P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3647–3649 | `Event_desc_7P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3651–3653 | `EventAction_7P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3658–3660 | `EventTime_8P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3662–3664 | `Event_desc_8P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3666–3668 | `EventAction_8P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3672–3674 | `EventTime_9P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3676–3678 | `Event_desc_9P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3680–3682 | `EventAction_9P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3689–3691 | `Career_LocationTarget_1P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3697–3699 | `Career_Suspects_1P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3705–3707 | `Objective_1P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3710–3712 | `Objective_2P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3714–3716 | `Objective_3P` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3724–3727 | `Career_CrimeInfoS` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3731–3733 | `EventTime_1S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3735–3737 | `Event_desc_1S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3739–3741 | `EventAction_1S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3746–3748 | `EventTime_2S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3750–3752 | `Event_desc_2S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3755–3757 | `EventAction_2S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3761–3763 | `EventTime_3S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3766–3768 | `Event_desc_3S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3771–3773 | `EventAction_3S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3779–3781 | `EventTime_4S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3784–3786 | `Event_desc_4S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3789–3791 | `EventAction_4S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3796–3798 | `EventTime_5S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3801–3803 | `Event_desc_5S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3806–3808 | `EventAction_5S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3820–3822 | `DemandTime_1S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3824–3826 | `Demand_1S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3828–3830 | `DemandDeadline_1S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3833–3835 | `DemandAction_1S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3840–3842 | `DemandTime_2S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3844–3846 | `Demand_2S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3848–3850 | `DemandDeadline_2S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3853–3855 | `DemandAction_2S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3861–3863 | `DemandTime_3S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3865–3867 | `Demand_3S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3869–3871 | `DemandDeadline_3S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3874–3876 | `DemandAction_3S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3889–3891 | `Career_Weapons_1S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3894–3896 | `Career_Weapons_2S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3904–3907 | `Career_Suspects_1S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3911–3913 | `Career_Suspects_2S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3922–3924 | `Career_Hostages_1S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3926–3928 | `Career_Hostages_2S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3935–3937 | `Career_LocationTarget_1S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3944–3946 | `Objective_1S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3948–3950 | `Objective_2S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3954–3956 | `Objective_3S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3959–3961 | `Objective_4S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3965–3967 | `Objective_5S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3970–3972 | `Objective_6S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3975–3977 | `Objective_7S` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3983–3985 | `Career_CrimeInfoX` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3989–3991 | `EventTime_1X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3993–3995 | `Event_desc_1X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 3997–3999 | `EventAction_1X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4004–4006 | `EventTime_2X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4008–4010 | `Event_desc_2X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4013–4015 | `EventAction_2X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4019–4021 | `EventTime_3X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4024–4026 | `Event_desc_3X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4029–4031 | `EventAction_3X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4042–4044 | `DemandTime_1X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4046–4048 | `Demand_1X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4050–4052 | `DemandDeadline_1X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4055–4057 | `DemandAction_1X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4062–4064 | `DemandTime_2X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4066–4068 | `Demand_2X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4070–4072 | `DemandDeadline_2X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4075–4077 | `DemandAction_2X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4086–4088 | `Witness_Name_1X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4090–4092 | `Witness_relation_1X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4094–4096 | `Witness_info_1X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4100–4102 | `Witness_Name_2X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4104–4106 | `Witness_relation_2X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4108–4110 | `Witness_info_2X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4116–4118 | `Witness_Name_3X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4120–4122 | `Witness_relation_3X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4124–4126 | `Witness_info_3X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4136–4138 | `Career_Weapons_1X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4146–4148 | `Career_Suspects_1X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4156–4158 | `Career_Hostages_1X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4161–4163 | `Career_Hostages_2X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4166–4168 | `Career_Hostages_3X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4178–4180 | `Career_LocationTarget_1X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4187–4189 | `Objective_1X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4191–4193 | `Objective_2X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4195–4197 | `Objective_3X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4199–4201 | `Objective_4X` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4213–4215 | `Career_CrimeInfoY` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4220–4222 | `EventTime_1Y` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4224–4226 | `Event_desc_1Y` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4229–4231 | `EventAction_1Y` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4238–4240 | `Career_LocationTarget_1Y` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4247–4249 | `Career_Suspects_1Y` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4256–4258 | `Objective_1Y` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4261–4263 | `Objective_2Y` | L3/L6 | Open | Brief | R5c, H1/D9 |
| 4266–4268 | `Objective_3Y` | L3/L6 | Open | Brief | R5c, H1/D9 |

### MenuStrings single-line labels

| Line | Record kind | Phase | Status | Test | PAR |
|---:|---|---|---|---|---|
| 7 | Menu label | L3/L6 | Open | Text | D25 |
| 9 | Menu label | L3/L6 | Open | Text | D25 |
| 10 | Menu label | L3/L6 | Open | Text | D25 |
| 11 | Menu label | L3/L6 | Open | Text | D25 |
| 12 | Menu label | L3/L6 | Open | Text | D25 |
| 13 | Menu label | L3/L6 | Open | Text | D25 |
| 14 | Menu label | L3/L6 | Open | Text | D25 |
| 15 | Menu label | L3/L6 | Open | Text | D25 |
| 16 | Menu label | L3/L6 | Open | Text | D25 |
| 17 | Menu label | L3/L6 | Open | Text | D25 |
| 18 | Menu label | L3/L6 | Open | Text | D25 |
| 20 | Menu label | L3/L6 | Open | Text | D25 |
| 22 | Menu label | L3/L6 | Open | Text | D25 |
| 23 | Menu label | L3/L6 | Open | Text | D25 |
| 268 | Menu label | L3/L6 | Open | Text | D25 |
| 269 | Menu label | L3/L6 | Open | Text | D25 |
| 270 | Menu label | L3/L6 | Open | Text | D25 |
| 271 | Menu label | L3/L6 | Open | Text | D25 |
| 272 | Menu label | L3/L6 | Open | Text | D25 |
| 273 | Menu label | L3/L6 | Open | Text | D25 |
| 274 | Menu label | L3/L6 | Open | Text | D25 |
| 275 | Menu label | L3/L6 | Open | Text | D25 |
| 276 | Menu label | L3/L6 | Open | Text | D25 |
| 277 | Menu label | L3/L6 | Open | Text | D25 |
| 278 | Menu label | L3/L6 | Open | Text | D25 |
| 279 | Menu label | L3/L6 | Open | Text | D25 |
| 280 | Menu label | L3/L6 | Open | Text | D25 |
| 281 | Menu label | L3/L6 | Open | Text | D25 |
| 282 | Menu label | L3/L6 | Open | Text | D25 |
| 283 | Menu label | L3/L6 | Open | Text | D25 |
| 284 | Menu label | L3/L6 | Open | Text | D25 |
| 287 | Menu label | L3/L6 | Open | Text | D25 |
| 288 | Menu label | L3/L6 | Open | Text | D25 |
| 289 | Menu label | L3/L6 | Open | Text | D25 |
| 290 | Menu label | L3/L6 | Open | Text | D25 |
| 291 | Menu label | L3/L6 | Open | Text | D25 |
| 292 | Menu label | L3/L6 | Open | Text | D25 |
| 293 | Menu label | L3/L6 | Open | Text | D25 |
| 294 | Menu label | L3/L6 | Open | Text | D25 |
| 295 | Menu label | L3/L6 | Open | Text | D25 |
| 296 | Menu label | L3/L6 | Open | Text | D25 |
| 297 | Menu label | L3/L6 | Open | Text | D25 |
| 298 | Menu label | L3/L6 | Open | Text | D25 |
| 299 | Menu label | L3/L6 | Open | Text | D25 |
| 300 | Menu label | L3/L6 | Open | Text | D25 |
| 301 | Menu label | L3/L6 | Open | Text | D25 |
| 302 | Menu label | L3/L6 | Open | Text | D25 |
| 303 | Menu label | L3/L6 | Open | Text | D25 |
| 304 | Menu label | L3/L6 | Open | Text | D25 |
| 306 | Menu label | L3/L6 | Open | Text | D25 |
| 308 | Menu label | L3/L6 | Open | Text | D25 |
| 309 | Menu label | L3/L6 | Open | Text | D25 |
| 310 | Menu label | L3/L6 | Open | Text | D25 |
| 311 | Menu label | L3/L6 | Open | Text | D25 |
| 312 | Menu label | L3/L6 | Open | Text | D25 |
| 313 | Menu label | L3/L6 | Open | Text | D25 |
| 314 | Menu label | L3/L6 | Open | Text | D25 |
| 315 | Menu label | L3/L6 | Open | Text | D25 |
| 317 | Menu label | L3/L6 | Open | Text | D25 |
| 318 | Menu label | L3/L6 | Open | Text | D25 |
| 319 | Menu label | L3/L6 | Open | Text | D25 |
| 320 | Menu label | L3/L6 | Open | Text | D25 |
| 321 | Menu label | L3/L6 | Open | Text | D25 |
| 323 | Menu label | L3/L6 | Open | Text | D25 |
| 324 | Menu label | L3/L6 | Open | Text | D25 |
| 325 | Menu label | L3/L6 | Open | Text | D25 |
| 326 | Menu label | L3/L6 | Open | Text | D25 |
| 327 | Menu label | L3/L6 | Open | Text | D25 |
| 328 | Menu label | L3/L6 | Open | Text | D25 |
| 329 | Menu label | L3/L6 | Open | Text | D25 |
| 330 | Menu label | L3/L6 | Open | Text | D25 |
| 331 | Menu label | L3/L6 | Open | Text | D25 |
| 333 | Menu label | L3/L6 | Open | Text | D25 |
| 334 | Menu label | L3/L6 | Open | Text | D25 |
| 335 | Menu label | L3/L6 | Open | Text | D25 |
| 336 | Menu label | L3/L6 | Open | Text | D25 |
| 337 | Menu label | L3/L6 | Open | Text | D25 |
| 338 | Menu label | L3/L6 | Open | Text | D25 |
| 339 | Menu label | L3/L6 | Open | Text | D25 |
| 340 | Menu label | L3/L6 | Open | Text | D25 |
| 341 | Menu label | L3/L6 | Open | Text | D25 |
| 342 | Menu label | L3/L6 | Open | Text | D25 |
| 343 | Menu label | L3/L6 | Open | Text | D25 |
| 344 | Menu label | L3/L6 | Open | Text | D25 |
| 345 | Menu label | L3/L6 | Open | Text | D25 |
| 347 | Menu label | L3/L6 | Open | Text | D25 |
| 348 | Menu label | L3/L6 | Open | Text | D25 |
| 349 | Menu label | L3/L6 | Open | Text | D25 |
| 574 | Menu label | L3/L6 | Open | Text | D25 |
| 575 | Menu label | L3/L6 | Open | Text | D25 |
| 576 | Menu label | L3/L6 | Open | Text | D25 |
| 577 | Menu label | L3/L6 | Open | Text | D25 |
| 578 | Menu label | L3/L6 | Open | Text | D25 |
| 579 | Menu label | L3/L6 | Open | Text | D25 |
| 580 | Menu label | L3/L6 | Open | Text | D25 |
| 581 | Menu label | L3/L6 | Open | Text | D25 |
| 582 | Menu label | L3/L6 | Open | Text | D25 |
| 583 | Menu label | L3/L6 | Open | Text | D25 |
| 584 | Menu label | L3/L6 | Open | Text | D25 |
| 585 | Menu label | L3/L6 | Open | Text | D25 |
| 586 | Menu label | L3/L6 | Open | Text | D25 |
| 587 | Menu label | L3/L6 | Open | Text | D25 |
| 588 | Menu label | L3/L6 | Open | Text | D25 |
| 593 | Menu label | L3/L6 | Open | Text | D25 |
| 595 | Menu label | L3/L6 | Open | Text | D25 |
| 596 | Menu label | L3/L6 | Open | Text | D25 |
| 597 | Menu label | L3/L6 | Open | Text | D25 |
| 598 | Menu label | L3/L6 | Open | Text | D25 |
| 599 | Menu label | L3/L6 | Open | Text | D25 |
| 600 | Menu label | L3/L6 | Open | Text | D25 |
| 602 | Menu label | L3/L6 | Open | Text | D25 |
| 603 | Menu label | L3/L6 | Open | Text | D25 |
| 604 | Menu label | L3/L6 | Open | Text | D25 |
| 605 | Menu label | L3/L6 | Open | Text | D25 |
| 606 | Menu label | L3/L6 | Open | Text | D25 |
| 608 | Menu label | L3/L6 | Open | Text | D25 |
| 609 | Menu label | L3/L6 | Open | Text | D25 |
| 610 | Menu label | L3/L6 | Open | Text | D25 |
| 611 | Menu label | L3/L6 | Open | Text | D25 |
| 613 | Menu label | L3/L6 | Open | Text | D25 |
| 614 | Menu label | L3/L6 | Open | Text | D25 |
| 616 | Menu label | L3/L6 | Open | Text | D25 |
| 617 | Menu label | L3/L6 | Open | Text | D25 |
| 619 | Menu label | L3/L6 | Open | Text | D25 |
| 620 | Menu label | L3/L6 | Open | Text | D25 |
| 621 | Menu label | L3/L6 | Open | Text | D25 |
| 622 | Menu label | L3/L6 | Open | Text | D25 |
| 624 | Menu label | L3/L6 | Open | Text | D25 |
| 625 | Menu label | L3/L6 | Open | Text | D25 |
| 626 | Menu label | L3/L6 | Open | Text | D25 |
| 627 | Menu label | L3/L6 | Open | Text | D25 |
| 629 | Menu label | L3/L6 | Open | Text | D25 |
| 630 | Menu label | L3/L6 | Open | Text | D25 |
| 632 | Menu label | L3/L6 | Open | Text | D25 |
| 633 | Menu label | L3/L6 | Open | Text | D25 |
| 635 | Menu label | L3/L6 | Open | Text | D25 |
| 637 | Menu label | L3/L6 | Open | Text | D25 |
| 638 | Menu label | L3/L6 | Open | Text | D25 |
| 639 | Menu label | L3/L6 | Open | Text | D25 |
| 640 | Menu label | L3/L6 | Open | Text | D25 |
| 641 | Menu label | L3/L6 | Open | Text | D25 |
| 642 | Menu label | L3/L6 | Open | Text | D25 |
| 643 | Menu label | L3/L6 | Open | Text | D25 |
| 644 | Menu label | L3/L6 | Open | Text | D25 |
| 645 | Menu label | L3/L6 | Open | Text | D25 |
| 646 | Menu label | L3/L6 | Open | Text | D25 |
| 647 | Menu label | L3/L6 | Open | Text | D25 |
| 648 | Menu label | L3/L6 | Open | Text | D25 |
| 649 | Menu label | L3/L6 | Open | Text | D25 |
| 650 | Menu label | L3/L6 | Open | Text | D25 |
| 651 | Menu label | L3/L6 | Open | Text | D25 |
| 652 | Menu label | L3/L6 | Open | Text | D25 |
| 653 | Menu label | L3/L6 | Open | Text | D25 |
| 654 | Menu label | L3/L6 | Open | Text | D25 |
| 655 | Menu label | L3/L6 | Open | Text | D25 |
| 656 | Menu label | L3/L6 | Open | Text | D25 |
| 657 | Menu label | L3/L6 | Open | Text | D25 |
| 658 | Menu label | L3/L6 | Open | Text | D25 |
| 659 | Menu label | L3/L6 | Open | Text | D25 |
| 660 | Menu label | L3/L6 | Open | Text | D25 |
| 661 | Menu label | L3/L6 | Open | Text | D25 |
| 662 | Menu label | L3/L6 | Open | Text | D25 |
| 663 | Menu label | L3/L6 | Open | Text | D25 |
| 664 | Menu label | L3/L6 | Open | Text | D25 |
| 665 | Menu label | L3/L6 | Open | Text | D25 |
| 666 | Menu label | L3/L6 | Open | Text | D25 |
| 667 | Menu label | L3/L6 | Open | Text | D25 |
| 668 | Menu label | L3/L6 | Open | Text | D25 |
| 669 | Menu label | L3/L6 | Open | Text | D25 |
| 670 | Menu label | L3/L6 | Open | Text | D25 |
| 671 | Menu label | L3/L6 | Open | Text | D25 |
| 672 | Menu label | L3/L6 | Open | Text | D25 |
| 673 | Menu label | L3/L6 | Open | Text | D25 |
| 674 | Menu label | L3/L6 | Open | Text | D25 |
| 675 | Menu label | L3/L6 | Open | Text | D25 |
| 676 | Menu label | L3/L6 | Open | Text | D25 |
| 677 | Menu label | L3/L6 | Open | Text | D25 |
| 678 | Menu label | L3/L6 | Open | Text | D25 |
| 679 | Menu label | L3/L6 | Open | Text | D25 |
| 680 | Menu label | L3/L6 | Open | Text | D25 |
| 681 | Menu label | L3/L6 | Open | Text | D25 |
| 682 | Menu label | L3/L6 | Open | Text | D25 |
| 683 | Menu label | L3/L6 | Open | Text | D25 |
| 684 | Menu label | L3/L6 | Open | Text | D25 |
| 685 | Menu label | L3/L6 | Open | Text | D25 |
| 686 | Menu label | L3/L6 | Open | Text | D25 |
| 687 | Menu label | L3/L6 | Open | Text | D25 |
| 688 | Menu label | L3/L6 | Open | Text | D25 |
| 689 | Menu label | L3/L6 | Open | Text | D25 |
| 690 | Menu label | L3/L6 | Open | Text | D25 |
| 693 | Menu label | L3/L6 | Open | Text | D25 |
| 694 | Menu label | L3/L6 | Open | Text | D25 |
| 695 | Menu label | L3/L6 | Open | Text | D25 |
| 696 | Menu label | L3/L6 | Open | Text | D25 |
| 698 | Menu label | L3/L6 | Open | Text | D25 |
| 699 | Menu label | L3/L6 | Open | Text | D25 |
| 700 | Menu label | L3/L6 | Open | Text | D25 |
| 701 | Menu label | L3/L6 | Open | Text | D25 |
| 702 | Menu label | L3/L6 | Open | Text | D25 |
| 704 | Menu label | L3/L6 | Open | Text | D25 |
| 705 | Menu label | L3/L6 | Open | Text | D25 |
| 706 | Menu label | L3/L6 | Open | Text | D25 |
| 707 | Menu label | L3/L6 | Open | Text | D25 |
| 708 | Menu label | L3/L6 | Open | Text | D25 |
| 710 | Menu label | L3/L6 | Open | Text | D25 |
| 711 | Menu label | L3/L6 | Open | Text | D25 |
| 712 | Menu label | L3/L6 | Open | Text | D25 |
| 713 | Menu label | L3/L6 | Open | Text | D25 |
| 714 | Menu label | L3/L6 | Open | Text | D25 |
| 715 | Menu label | L3/L6 | Open | Text | D25 |
| 719 | Menu label | L3/L6 | Open | Text | D25 |
| 720 | Menu label | L3/L6 | Open | Text | D25 |
| 721 | Menu label | L3/L6 | Open | Text | D25 |
| 722 | Menu label | L3/L6 | Open | Text | D25 |
| 723 | Menu label | L3/L6 | Open | Text | D25 |
| 725 | Menu label | L3/L6 | Open | Text | D25 |
| 726 | Menu label | L3/L6 | Open | Text | D25 |
| 728 | Menu label | L3/L6 | Open | Text | D25 |
| 729 | Menu label | L3/L6 | Open | Text | D25 |
| 730 | Menu label | L3/L6 | Open | Text | D25 |
| 731 | Menu label | L3/L6 | Open | Text | D25 |
| 732 | Menu label | L3/L6 | Open | Text | D25 |
| 733 | Menu label | L3/L6 | Open | Text | D25 |
| 734 | Menu label | L3/L6 | Open | Text | D25 |
| 735 | Menu label | L3/L6 | Open | Text | D25 |
| 736 | Menu label | L3/L6 | Open | Text | D25 |
| 737 | Menu label | L3/L6 | Open | Text | D25 |
| 738 | Menu label | L3/L6 | Open | Text | D25 |
| 739 | Menu label | L3/L6 | Open | Text | D25 |
| 740 | Menu label | L3/L6 | Open | Text | D25 |
| 741 | Menu label | L3/L6 | Open | Text | D25 |
| 742 | Menu label | L3/L6 | Open | Text | D25 |
| 743 | Menu label | L3/L6 | Open | Text | D25 |
| 744 | Menu label | L3/L6 | Open | Text | D25 |
| 745 | Menu label | L3/L6 | Open | Text | D25 |
| 746 | Menu label | L3/L6 | Open | Text | D25 |
| 747 | Menu label | L3/L6 | Open | Text | D25 |
| 748 | Menu label | L3/L6 | Open | Text | D25 |
| 749 | Menu label | L3/L6 | Open | Text | D25 |
| 750 | Menu label | L3/L6 | Open | Text | D25 |
| 751 | Menu label | L3/L6 | Open | Text | D25 |
| 752 | Menu label | L3/L6 | Open | Text | D25 |
| 753 | Menu label | L3/L6 | Open | Text | D25 |
| 754 | Menu label | L3/L6 | Open | Text | D25 |
| 755 | Menu label | L3/L6 | Open | Text | D25 |
| 759 | Menu label | L3/L6 | Open | Text | D25 |
| 760 | Menu label | L3/L6 | Open | Text | D25 |
| 761 | Menu label | L3/L6 | Open | Text | D25 |
| 762 | Menu label | L3/L6 | Open | Text | D25 |
| 763 | Menu label | L3/L6 | Open | Text | D25 |
| 764 | Menu label | L3/L6 | Open | Text | D25 |
| 765 | Menu label | L3/L6 | Open | Text | D25 |
| 766 | Menu label | L3/L6 | Open | Text | D25 |
| 767 | Menu label | L3/L6 | Open | Text | D25 |
| 768 | Menu label | L3/L6 | Open | Text | D25 |
| 769 | Menu label | L3/L6 | Open | Text | D25 |
| 770 | Menu label | L3/L6 | Open | Text | D25 |
| 771 | Menu label | L3/L6 | Open | Text | D25 |
| 772 | Menu label | L3/L6 | Open | Text | D25 |
| 773 | Menu label | L3/L6 | Open | Text | D25 |
| 774 | Menu label | L3/L6 | Open | Text | D25 |
| 775 | Menu label | L3/L6 | Open | Text | D25 |
| 776 | Menu label | L3/L6 | Open | Text | D25 |
| 777 | Menu label | L3/L6 | Open | Text | D25 |
| 778 | Menu label | L3/L6 | Open | Text | D25 |
| 779 | Menu label | L3/L6 | Open | Text | D25 |
| 780 | Menu label | L3/L6 | Open | Text | D25 |
| 781 | Menu label | L3/L6 | Open | Text | D25 |
| 782 | Menu label | L3/L6 | Open | Text | D25 |
| 783 | Menu label | L3/L6 | Open | Text | D25 |
| 784 | Menu label | L3/L6 | Open | Text | D25 |
| 785 | Menu label | L3/L6 | Open | Text | D25 |
| 786 | Menu label | L3/L6 | Open | Text | D25 |
| 787 | Menu label | L3/L6 | Open | Text | D25 |
| 788 | Menu label | L3/L6 | Open | Text | D25 |
| 789 | Menu label | L3/L6 | Open | Text | D25 |
| 790 | Menu label | L3/L6 | Open | Text | D25 |
| 791 | Menu label | L3/L6 | Open | Text | D25 |
| 792 | Menu label | L3/L6 | Open | Text | D25 |
| 793 | Menu label | L3/L6 | Open | Text | D25 |
| 794 | Menu label | L3/L6 | Open | Text | D25 |
| 795 | Menu label | L3/L6 | Open | Text | D25 |
| 796 | Menu label | L3/L6 | Open | Text | D25 |
| 797 | Menu label | L3/L6 | Open | Text | D25 |
| 798 | Menu label | L3/L6 | Open | Text | D25 |
| 799 | Menu label | L3/L6 | Open | Text | D25 |
| 800 | Menu label | L3/L6 | Open | Text | D25 |
| 806 | Menu label | L3/L6 | Open | Text | D25 |
| 807 | Menu label | L3/L6 | Open | Text | D25 |
| 808 | Menu label | L3/L6 | Open | Text | D25 |
| 809 | Menu label | L3/L6 | Open | Text | D25 |
| 810 | Menu label | L3/L6 | Open | Text | D25 |
| 811 | Menu label | L3/L6 | Open | Text | D25 |
| 812 | Menu label | L3/L6 | Open | Text | D25 |
| 813 | Menu label | L3/L6 | Open | Text | D25 |
| 814 | Menu label | L3/L6 | Open | Text | D25 |
| 815 | Menu label | L3/L6 | Open | Text | D25 |
| 816 | Menu label | L3/L6 | Open | Text | D25 |
| 817 | Menu label | L3/L6 | Open | Text | D25 |
| 818 | Menu label | L3/L6 | Open | Text | D25 |
| 819 | Menu label | L3/L6 | Open | Text | D25 |
| 820 | Menu label | L3/L6 | Open | Text | D25 |
| 821 | Menu label | L3/L6 | Open | Text | D25 |
| 822 | Menu label | L3/L6 | Open | Text | D25 |
| 823 | Menu label | L3/L6 | Open | Text | D25 |
| 824 | Menu label | L3/L6 | Open | Text | D25 |
| 825 | Menu label | L3/L6 | Open | Text | D25 |
| 826 | Menu label | L3/L6 | Open | Text | D25 |
| 827 | Menu label | L3/L6 | Open | Text | D25 |
| 828 | Menu label | L3/L6 | Open | Text | D25 |
| 829 | Menu label | L3/L6 | Open | Text | D25 |
| 830 | Menu label | L3/L6 | Open | Text | D25 |
| 831 | Menu label | L3/L6 | Open | Text | D25 |
| 832 | Menu label | L3/L6 | Open | Text | D25 |
| 833 | Menu label | L3/L6 | Open | Text | D25 |
| 834 | Menu label | L3/L6 | Open | Text | D25 |
| 835 | Menu label | L3/L6 | Open | Text | D25 |
| 836 | Menu label | L3/L6 | Open | Text | D25 |
| 837 | Menu label | L3/L6 | Open | Text | D25 |
| 838 | Menu label | L3/L6 | Open | Text | D25 |
| 839 | Menu label | L3/L6 | Open | Text | D25 |
| 840 | Menu label | L3/L6 | Open | Text | D25 |
| 841 | Menu label | L3/L6 | Open | Text | D25 |
| 842 | Menu label | L3/L6 | Open | Text | D25 |
| 843 | Menu label | L3/L6 | Open | Text | D25 |
| 844 | Menu label | L3/L6 | Open | Text | D25 |
| 845 | Menu label | L3/L6 | Open | Text | D25 |
| 846 | Menu label | L3/L6 | Open | Text | D25 |
| 847 | Menu label | L3/L6 | Open | Text | D25 |
| 848 | Menu label | L3/L6 | Open | Text | D25 |
| 849 | Menu label | L3/L6 | Open | Text | D25 |
| 850 | Menu label | L3/L6 | Open | Text | D25 |
| 851 | Menu label | L3/L6 | Open | Text | D25 |
| 1267 | Menu label | L3/L6 | Open | Text | D25 |
| 1268 | Menu label | L3/L6 | Open | Text | D25 |
| 1269 | Menu label | L3/L6 | Open | Text | D25 |
| 4297 | Menu label | L3/L6 | Open | Text | D25 |
| 4298 | Menu label | L3/L6 | Open | Text | D25 |
| 4299 | Menu label | L3/L6 | Open | Text | D25 |
| 4300 | Menu label | L3/L6 | Open | Text | D25 |
| 4301 | Menu label | L3/L6 | Open | Text | D25 |
| 4302 | Menu label | L3/L6 | Open | Text | D25 |
| 4303 | Menu label | L3/L6 | Open | Text | D25 |
| 4304 | Menu label | L3/L6 | Open | Text | D25 |
| 4305 | Menu label | L3/L6 | Open | Text | D25 |
| 4306 | Menu label | L3/L6 | Open | Text | D25 |
| 4307 | Menu label | L3/L6 | Open | Text | D25 |
| 4308 | Menu label | L3/L6 | Open | Text | D25 |
| 4309 | Menu label | L3/L6 | Open | Text | D25 |
| 4310 | Menu label | L3/L6 | Open | Text | D25 |
| 4311 | Menu label | L3/L6 | Open | Text | D25 |
| 4312 | Menu label | L3/L6 | Open | Text | D25 |
| 4314 | Menu label | L3/L6 | Open | Text | D25 |
| 4315 | Menu label | L3/L6 | Open | Text | D25 |
| 4316 | Menu label | L3/L6 | Open | Text | D25 |
| 4317 | Menu label | L3/L6 | Open | Text | D25 |
| 4318 | Menu label | L3/L6 | Open | Text | D25 |
| 4319 | Menu label | L3/L6 | Open | Text | D25 |
| 4320 | Menu label | L3/L6 | Open | Text | D25 |
| 4321 | Menu label | L3/L6 | Open | Text | D25 |
| 4322 | Menu label | L3/L6 | Open | Text | D25 |
| 4323 | Menu label | L3/L6 | Open | Text | D25 |
| 4324 | Menu label | L3/L6 | Open | Text | D25 |
| 4325 | Menu label | L3/L6 | Open | Text | D25 |
| 4326 | Menu label | L3/L6 | Open | Text | D25 |
| 4327 | Menu label | L3/L6 | Open | Text | D25 |
| 4328 | Menu label | L3/L6 | Open | Text | D25 |
| 4329 | Menu label | L3/L6 | Open | Text | D25 |
| 4331 | Menu label | L3/L6 | Open | Text | D25 |
| 4332 | Menu label | L3/L6 | Open | Text | D25 |
| 4333 | Menu label | L3/L6 | Open | Text | D25 |
| 4334 | Menu label | L3/L6 | Open | Text | D25 |
| 4335 | Menu label | L3/L6 | Open | Text | D25 |
| 4336 | Menu label | L3/L6 | Open | Text | D25 |
| 4337 | Menu label | L3/L6 | Open | Text | D25 |
| 4338 | Menu label | L3/L6 | Open | Text | D25 |
| 4339 | Menu label | L3/L6 | Open | Text | D25 |
| 4340 | Menu label | L3/L6 | Open | Text | D25 |
| 4341 | Menu label | L3/L6 | Open | Text | D25 |
| 4342 | Menu label | L3/L6 | Open | Text | D25 |
| 4343 | Menu label | L3/L6 | Open | Text | D25 |
| 4344 | Menu label | L3/L6 | Open | Text | D25 |
| 4345 | Menu label | L3/L6 | Open | Text | D25 |
| 4346 | Menu label | L3/L6 | Open | Text | D25 |
| 4348 | Menu label | L3/L6 | Open | Text | D25 |
| 4349 | Menu label | L3/L6 | Open | Text | D25 |
| 4350 | Menu label | L3/L6 | Open | Text | D25 |
| 4352 | Menu label | L3/L6 | Open | Text | D25 |
| 4353 | Menu label | L3/L6 | Open | Text | D25 |
| 4354 | Menu label | L3/L6 | Open | Text | D25 |
| 4356 | Menu label | L3/L6 | Open | Text | D25 |
| 4357 | Menu label | L3/L6 | Open | Text | D25 |
| 4358 | Menu label | L3/L6 | Open | Text | D25 |
| 4360 | Menu label | L3/L6 | Open | Text | D25 |
| 4361 | Menu label | L3/L6 | Open | Text | D25 |
| 4362 | Menu label | L3/L6 | Open | Text | D25 |
| 4364 | Menu label | L3/L6 | Open | Text | D25 |
| 4365 | Menu label | L3/L6 | Open | Text | D25 |
| 4366 | Menu label | L3/L6 | Open | Text | D25 |
| 4368 | Menu label | L3/L6 | Open | Text | D25 |
| 4369 | Menu label | L3/L6 | Open | Text | D25 |
| 4370 | Menu label | L3/L6 | Open | Text | D25 |
| 4372 | Menu label | L3/L6 | Open | Text | D25 |
| 4373 | Menu label | L3/L6 | Open | Text | D25 |
| 4374 | Menu label | L3/L6 | Open | Text | D25 |
| 4376 | Menu label | L3/L6 | Open | Text | D25 |
| 4377 | Menu label | L3/L6 | Open | Text | D25 |
| 4378 | Menu label | L3/L6 | Open | Text | D25 |
| 4380 | Menu label | L3/L6 | Open | Text | D25 |
| 4381 | Menu label | L3/L6 | Open | Text | D25 |
| 4382 | Menu label | L3/L6 | Open | Text | D25 |
| 4384 | Menu label | L3/L6 | Open | Text | D25 |
| 4385 | Menu label | L3/L6 | Open | Text | D25 |
| 4386 | Menu label | L3/L6 | Open | Text | D25 |
| 4388 | Menu label | L3/L6 | Open | Text | D25 |
| 4389 | Menu label | L3/L6 | Open | Text | D25 |
| 4390 | Menu label | L3/L6 | Open | Text | D25 |
| 4392 | Menu label | L3/L6 | Open | Text | D25 |
| 4393 | Menu label | L3/L6 | Open | Text | D25 |
| 4394 | Menu label | L3/L6 | Open | Text | D25 |
| 4396 | Menu label | L3/L6 | Open | Text | D25 |
| 4397 | Menu label | L3/L6 | Open | Text | D25 |
| 4398 | Menu label | L3/L6 | Open | Text | D25 |
| 4400 | Menu label | L3/L6 | Open | Text | D25 |
| 4401 | Menu label | L3/L6 | Open | Text | D25 |
| 4402 | Menu label | L3/L6 | Open | Text | D25 |
| 4404 | Menu label | L3/L6 | Open | Text | D25 |
| 4405 | Menu label | L3/L6 | Open | Text | D25 |
| 4406 | Menu label | L3/L6 | Open | Text | D25 |
| 4408 | Menu label | L3/L6 | Open | Text | D25 |
| 4409 | Menu label | L3/L6 | Open | Text | D25 |
| 4410 | Menu label | L3/L6 | Open | Text | D25 |
| 4412 | Menu label | L3/L6 | Open | Text | D25 |
| 4413 | Menu label | L3/L6 | Open | Text | D25 |
| 4414 | Menu label | L3/L6 | Open | Text | D25 |
| 4416 | Menu label | L3/L6 | Open | Text | D25 |
| 4417 | Menu label | L3/L6 | Open | Text | D25 |
| 4418 | Menu label | L3/L6 | Open | Text | D25 |
| 4420 | Menu label | L3/L6 | Open | Text | D25 |
| 4421 | Menu label | L3/L6 | Open | Text | D25 |
| 4422 | Menu label | L3/L6 | Open | Text | D25 |
| 4424 | Menu label | L3/L6 | Open | Text | D25 |
| 4425 | Menu label | L3/L6 | Open | Text | D25 |
| 4426 | Menu label | L3/L6 | Open | Text | D25 |
| 4435 | Menu label | L3/L6 | Open | Text | D25 |
| 4436 | Menu label | L3/L6 | Open | Text | D25 |
| 4437 | Menu label | L3/L6 | Open | Text | D25 |
| 4438 | Menu label | L3/L6 | Open | Text | D25 |
| 4439 | Menu label | L3/L6 | Open | Text | D25 |
| 4441 | Menu label | L3/L6 | Open | Text | D25 |
| 4442 | Menu label | L3/L6 | Open | Text | D25 |
| 4443 | Menu label | L3/L6 | Open | Text | D25 |
| 4444 | Menu label | L3/L6 | Open | Text | D25 |
| 4445 | Menu label | L3/L6 | Open | Text | D25 |
| 4446 | Menu label | L3/L6 | Open | Text | D25 |
| 4447 | Menu label | L3/L6 | Open | Text | D25 |
| 4448 | Menu label | L3/L6 | Open | Text | D25 |
| 4449 | Menu label | L3/L6 | Open | Text | D25 |
| 4450 | Menu label | L3/L6 | Open | Text | D25 |
| 4451 | Menu label | L3/L6 | Open | Text | D25 |
| 4452 | Menu label | L3/L6 | Open | Text | D25 |
| 4453 | Menu label | L3/L6 | Open | Text | D25 |
| 4454 | Menu label | L3/L6 | Open | Text | D25 |
| 4455 | Menu label | L3/L6 | Open | Text | D25 |
| 4456 | Menu label | L3/L6 | Open | Text | D25 |
| 4457 | Menu label | L3/L6 | Open | Text | D25 |
| 4458 | Menu label | L3/L6 | Open | Text | D25 |
| 4459 | Menu label | L3/L6 | Open | Text | D25 |
| 4460 | Menu label | L3/L6 | Open | Text | D25 |
| 4461 | Menu label | L3/L6 | Open | Text | D25 |
| 4462 | Menu label | L3/L6 | Open | Text | D25 |
| 4463 | Menu label | L3/L6 | Open | Text | D25 |
| 4464 | Menu label | L3/L6 | Open | Text | D25 |
| 4465 | Menu label | L3/L6 | Open | Text | D25 |
| 4466 | Menu label | L3/L6 | Open | Text | D25 |
| 4467 | Menu label | L3/L6 | Open | Text | D25 |
| 4468 | Menu label | L3/L6 | Open | Text | D25 |
| 4469 | Menu label | L3/L6 | Open | Text | D25 |
| 4470 | Menu label | L3/L6 | Open | Text | D25 |
| 4471 | Menu label | L3/L6 | Open | Text | D25 |
| 4472 | Menu label | L3/L6 | Open | Text | D25 |
| 4473 | Menu label | L3/L6 | Open | Text | D25 |
| 4475 | Menu label | L3/L6 | Open | Text | D25 |
| 4477 | Menu label | L3/L6 | Open | Text | D25 |
| 4481 | Menu label | L3/L6 | Open | Text | D25 |
| 4482 | Menu label | L3/L6 | Open | Text | D25 |
| 4483 | Menu label | L3/L6 | Open | Text | D25 |
| 4484 | Menu label | L3/L6 | Open | Text | D25 |
| 4485 | Menu label | L3/L6 | Open | Text | D25 |
| 4486 | Menu label | L3/L6 | Open | Text | D25 |
| 4487 | Menu label | L3/L6 | Open | Text | D25 |
| 4488 | Menu label | L3/L6 | Open | Text | D25 |
| 4489 | Menu label | L3/L6 | Open | Text | D25 |
| 4490 | Menu label | L3/L6 | Open | Text | D25 |
| 4491 | Menu label | L3/L6 | Open | Text | D25 |
| 4492 | Menu label | L3/L6 | Open | Text | D25 |
| 4493 | Menu label | L3/L6 | Open | Text | D25 |
| 4494 | Menu label | L3/L6 | Open | Text | D25 |
| 4495 | Menu label | L3/L6 | Open | Text | D25 |
| 4496 | Menu label | L3/L6 | Open | Text | D25 |
| 4497 | Menu label | L3/L6 | Open | Text | D25 |

### strings.dat records

| Line | Record kind | Phase | Status | Test | PAR |
|---:|---|---|---|---|---|
| 17 | Other string | L3/L6 | Open | Text | D25 |
| 22 | Other string | L3/L6 | Open | Text | D25 |
| 23 | Other string | L3/L6 | Open | Text | D25 |
| 24 | Other string | L3/L6 | Open | Text | D25 |
| 25 | Other string | L3/L6 | Open | Text | D25 |
| 26 | Other string | L3/L6 | Open | Text | D25 |
| 27 | Other string | L3/L6 | Open | Text | D25 |
| 28 | Other string | L3/L6 | Open | Text | D25 |
| 29 | Other string | L3/L6 | Open | Text | D25 |
| 30 | Other string | L3/L6 | Open | Text | D25 |
| 31 | Other string | L3/L6 | Open | Text | D25 |
| 32 | Other string | L3/L6 | Open | Text | D25 |
| 33 | Other string | L3/L6 | Open | Text | D25 |
| 35 | Other string | L3/L6 | Open | Text | D25 |
| 36 | Other string | L3/L6 | Open | Text | D25 |
| 37 | Other string | L3/L6 | Open | Text | D25 |
| 38 | Other string | L3/L6 | Open | Text | D25 |
| 39 | Other string | L3/L6 | Open | Text | D25 |
| 40 | Other string | L3/L6 | Open | Text | D25 |
| 41 | Other string | L3/L6 | Open | Text | D25 |
| 42 | Other string | L3/L6 | Open | Text | D25 |
| 43 | Other string | L3/L6 | Open | Text | D25 |
| 44 | Other string | L3/L6 | Open | Text | D25 |
| 45 | Other string | L3/L6 | Open | Text | D25 |
| 46 | Other string | L3/L6 | Open | Text | D25 |
| 47 | Other string | L3/L6 | Open | Text | D25 |
| 48 | Other string | L3/L6 | Open | Text | D25 |
| 49 | Other string | L3/L6 | Open | Text | D25 |
| 50 | Other string | L3/L6 | Open | Text | D25 |
| 51 | Other string | L3/L6 | Open | Text | D25 |
| 52 | Other string | L3/L6 | Open | Text | D25 |
| 53 | Other string | L3/L6 | Open | Text | D25 |
| 54 | Other string | L3/L6 | Open | Text | D25 |
| 55 | Other string | L3/L6 | Open | Text | D25 |
| 56 | Other string | L3/L6 | Open | Text | D25 |
| 61 | Other string | L3/L6 | Open | Text | D25 |
| 62 | Other string | L3/L6 | Open | Text | D25 |
| 63 | Other string | L3/L6 | Open | Text | D25 |
| 64 | Other string | L3/L6 | Open | Text | D25 |
| 65 | Other string | L3/L6 | Open | Text | D25 |
| 66 | Other string | L3/L6 | Open | Text | D25 |
| 67 | Other string | L3/L6 | Open | Text | D25 |
| 68 | Other string | L3/L6 | Open | Text | D25 |
| 69 | Other string | L3/L6 | Open | Text | D25 |
| 70 | Other string | L3/L6 | Open | Text | D25 |
| 71 | Other string | L3/L6 | Open | Text | D25 |
| 72 | Other string | L3/L6 | Open | Text | D25 |
| 73 | Other string | L3/L6 | Open | Text | D25 |
| 74 | Other string | L3/L6 | Open | Text | D25 |
| 75 | Other string | L3/L6 | Open | Text | D25 |
| 76 | Other string | L3/L6 | Open | Text | D25 |
| 78 | Other string | L3/L6 | Open | Text | D25 |
| 79 | Other string | L3/L6 | Open | Text | D25 |
| 80 | Other string | L3/L6 | Open | Text | D25 |
| 81 | Other string | L3/L6 | Open | Text | D25 |
| 82 | Other string | L3/L6 | Open | Text | D25 |
| 84 | Other string | L3/L6 | Open | Text | D25 |
| 85 | Other string | L3/L6 | Open | Text | D25 |
| 86 | Other string | L3/L6 | Open | Text | D25 |
| 87 | Other string | L3/L6 | Open | Text | D25 |
| 89 | Other string | L3/L6 | Open | Text | D25 |
| 90 | Other string | L3/L6 | Open | Text | D25 |
| 91 | Other string | L3/L6 | Open | Text | D25 |
| 92 | Other string | L3/L6 | Open | Text | D25 |
| 93 | Other string | L3/L6 | Open | Text | D25 |
| 94 | Other string | L3/L6 | Open | Text | D25 |
| 99 | Other string | L3/L6 | Open | Text | D25 |
| 104 | Other string | L3/L6 | Open | Text | D25 |
| 105 | Other string | L3/L6 | Open | Text | D25 |
| 110 | Other string | L3/L6 | Open | Text | D25 |
| 111 | Other string | L3/L6 | Open | Text | D25 |
| 112 | Other string | L3/L6 | Open | Text | D25 |
| 117 | Other string | L3/L6 | Open | Text | D25 |
| 118 | Other string | L3/L6 | Open | Text | D25 |
| 119 | Other string | L3/L6 | Open | Text | D25 |
| 120 | Other string | L3/L6 | Open | Text | D25 |
| 121 | Other string | L3/L6 | Open | Text | D25 |
| 122 | Other string | L3/L6 | Open | Text | D25 |
| 123 | Other string | L3/L6 | Open | Text | D25 |
| 124 | Other string | L3/L6 | Open | Text | D25 |
| 125 | Other string | L3/L6 | Open | Text | D25 |
| 126 | Other string | L3/L6 | Open | Text | D25 |
| 131 | Other string | L3/L6 | Open | Text | D25 |
| 132 | Other string | L3/L6 | Open | Text | D25 |
| 133 | Other string | L3/L6 | Open | Text | D25 |
| 134 | Other string | L3/L6 | Open | Text | D25 |
| 135 | Other string | L3/L6 | Open | Text | D25 |
| 136 | Other string | L3/L6 | Open | Text | D25 |
| 137 | Other string | L3/L6 | Open | Text | D25 |
| 138 | Other string | L3/L6 | Open | Text | D25 |
| 139 | Other string | L3/L6 | Open | Text | D25 |
| 140 | Other string | L3/L6 | Open | Text | D25 |
| 141 | Other string | L3/L6 | Open | Text | D25 |
| 142 | Other string | L3/L6 | Open | Text | D25 |
| 143 | Other string | L3/L6 | Open | Text | D25 |
| 144 | Other string | L3/L6 | Open | Text | D25 |
| 145 | Other string | L3/L6 | Open | Text | D25 |
| 146 | Other string | L3/L6 | Open | Text | D25 |
| 147 | Other string | L3/L6 | Open | Text | D25 |
| 148 | Other string | L3/L6 | Open | Text | D25 |
| 149 | Other string | L3/L6 | Open | Text | D25 |
| 150 | Other string | L3/L6 | Open | Text | D25 |
| 151 | Other string | L3/L6 | Open | Text | D25 |
| 152 | Other string | L3/L6 | Open | Text | D25 |
| 157 | Other string | L3/L6 | Open | Text | D25 |
| 158 | Other string | L3/L6 | Open | Text | D25 |
| 159 | Other string | L3/L6 | Open | Text | D25 |
| 160 | Other string | L3/L6 | Open | Text | D25 |
| 161 | Other string | L3/L6 | Open | Text | D25 |
| 162 | Other string | L3/L6 | Open | Text | D25 |
| 163 | Other string | L3/L6 | Open | Text | D25 |
| 168 | Other string | L3/L6 | Open | Text | D25 |
| 169 | Other string | L3/L6 | Open | Text | D25 |
| 170 | Other string | L3/L6 | Open | Text | D25 |
| 171 | Other string | L3/L6 | Open | Text | D25 |
| 172 | Other string | L3/L6 | Open | Text | D25 |
| 173 | Other string | L3/L6 | Open | Text | D25 |
| 174 | Other string | L3/L6 | Open | Text | D25 |
| 175 | Other string | L3/L6 | Open | Text | D25 |
| 176 | Other string | L3/L6 | Open | Text | D25 |
| 177 | Other string | L3/L6 | Open | Text | D25 |
| 178 | Other string | L3/L6 | Open | Text | D25 |
| 179 | Other string | L3/L6 | Open | Text | D25 |
| 180 | Other string | L3/L6 | Open | Text | D25 |
| 181 | Other string | L3/L6 | Open | Text | D25 |
| 182 | Other string | L3/L6 | Open | Text | D25 |
| 183 | Other string | L3/L6 | Open | Text | D25 |
| 184 | Other string | L3/L6 | Open | Text | D25 |
| 185 | Other string | L3/L6 | Open | Text | D25 |
| 186 | Other string | L3/L6 | Open | Text | D25 |
| 187 | Other string | L3/L6 | Open | Text | D25 |
| 188 | Other string | L3/L6 | Open | Text | D25 |
| 189 | Other string | L3/L6 | Open | Text | D25 |
| 190 | Other string | L3/L6 | Open | Text | D25 |
| 191 | Other string | L3/L6 | Open | Text | D25 |
| 197 | Other string | L3/L6 | Open | Text | D25 |
| 198 | Other string | L3/L6 | Open | Text | D25 |
| 199 | Other string | L3/L6 | Open | Text | D25 |
| 200 | Other string | L3/L6 | Open | Text | D25 |
| 201 | Other string | L3/L6 | Open | Text | D25 |
| 202 | Other string | L3/L6 | Open | Text | D25 |
| 203 | Other string | L3/L6 | Open | Text | D25 |
| 204 | Other string | L3/L6 | Open | Text | D25 |
| 205 | Other string | L3/L6 | Open | Text | D25 |
| 206 | Other string | L3/L6 | Open | Text | D25 |
| 207 | Other string | L3/L6 | Open | Text | D25 |
| 208 | Other string | L3/L6 | Open | Text | D25 |
| 209 | Other string | L3/L6 | Open | Text | D25 |
| 210 | Other string | L3/L6 | Open | Text | D25 |
| 211 | Other string | L3/L6 | Open | Text | D25 |
| 212 | Other string | L3/L6 | Open | Text | D25 |
| 214 | Other string | L3/L6 | Open | Text | D25 |
| 215 | Other string | L3/L6 | Open | Text | D25 |
| 216 | Other string | L3/L6 | Open | Text | D25 |
| 217 | Other string | L3/L6 | Open | Text | D25 |
| 218 | Other string | L3/L6 | Open | Text | D25 |
| 219 | Other string | L3/L6 | Open | Text | D25 |
| 220 | Other string | L3/L6 | Open | Text | D25 |
| 221 | Other string | L3/L6 | Open | Text | D25 |
| 237 | Other string | L3/L6 | Open | Text | D25 |
| 238 | Other string | L3/L6 | Open | Text | D25 |
| 239 | Other string | L3/L6 | Open | Text | D25 |
| 240 | Other string | L3/L6 | Open | Text | D25 |
| 241 | Other string | L3/L6 | Open | Text | D25 |
| 242 | Other string | L3/L6 | Open | Text | D25 |
| 243 | Other string | L3/L6 | Open | Text | D25 |
| 244 | Other string | L3/L6 | Open | Text | D25 |
| 245 | Other string | L3/L6 | Open | Text | D25 |
| 246 | Other string | L3/L6 | Open | Text | D25 |
| 247 | Other string | L3/L6 | Open | Text | D25 |
| 248 | Other string | L3/L6 | Open | Text | D25 |
| 249 | Other string | L3/L6 | Open | Text | D25 |
| 250 | Other string | L3/L6 | Open | Text | D25 |
| 251 | Other string | L3/L6 | Open | Text | D25 |
| 252 | Other string | L3/L6 | Open | Text | D25 |
| 255 | Other string | L3/L6 | Open | Text | D25 |
| 256 | Other string | L3/L6 | Open | Text | D25 |
| 257 | Other string | L3/L6 | Open | Text | D25 |
| 262 | Other string | L3/L6 | Open | Text | D25 |
| 263 | Other string | L3/L6 | Open | Text | D25 |
| 264 | Other string | L3/L6 | Open | Text | D25 |
| 265 | Other string | L3/L6 | Open | Text | D25 |
| 266 | Other string | L3/L6 | Open | Text | D25 |
| 267 | Other string | L3/L6 | Open | Text | D25 |
| 268 | Other string | L3/L6 | Open | Text | D25 |
| 269 | Other string | L3/L6 | Open | Text | D25 |
| 270 | Other string | L3/L6 | Open | Text | D25 |
| 271 | Other string | L3/L6 | Open | Text | D25 |
| 272 | Other string | L3/L6 | Open | Text | D25 |
| 273 | Other string | L3/L6 | Open | Text | D25 |
| 274 | Other string | L3/L6 | Open | Text | D25 |
| 275 | Other string | L3/L6 | Open | Text | D25 |
| 276 | Other string | L3/L6 | Open | Text | D25 |
| 277 | Other string | L3/L6 | Open | Text | D25 |
| 278 | Other string | L3/L6 | Open | Text | D25 |
| 279 | Other string | L3/L6 | Open | Text | D25 |
| 284 | Other string (repeated key) | L3/L6 | Open | Text | D25 |
| 285 | Other string | L3/L6 | Open | Text | D25 |
| 286 | Other string | L3/L6 | Open | Text | D25 |
| 287 | Other string | L3/L6 | Open | Text | D25 |
| 288 | Other string | L3/L6 | Open | Text | D25 |
| 289 | Other string | L3/L6 | Open | Text | D25 |
| 290 | Other string | L3/L6 | Open | Text | D25 |
| 291 | Other string | L3/L6 | Open | Text | D25 |
| 292 | Other string | L3/L6 | Open | Text | D25 |
| 293 | Other string | L3/L6 | Open | Text | D25 |
| 294 | Other string | L3/L6 | Open | Text | D25 |
| 295 | Other string | L3/L6 | Open | Text | D25 |
| 296 | Other string | L3/L6 | Open | Text | D25 |
| 297 | Other string | L3/L6 | Open | Text | D25 |
| 298 | Other string | L3/L6 | Open | Text | D25 |
| 299 | Other string | L3/L6 | Open | Text | D25 |
| 300 | Other string | L3/L6 | Open | Text | D25 |
| 301 | Other string | L3/L6 | Open | Text | D25 |
| 305 | Other string | L3/L6 | Open | Text | D25 |
| 306 | Other string | L3/L6 | Open | Text | D25 |
| 307 | Other string | L3/L6 | Open | Text | D25 |
| 308 | Other string | L3/L6 | Open | Text | D25 |
| 309 | Other string | L3/L6 | Open | Text | D25 |
| 310 | Other string | L3/L6 | Open | Text | D25 |
| 311 | Other string | L3/L6 | Open | Text | D25 |
| 312 | Other string | L3/L6 | Open | Text | D25 |
| 313 | Other string | L3/L6 | Open | Text | D25 |
| 314 | Other string | L3/L6 | Open | Text | D25 |
| 315 | Other string | L3/L6 | Open | Text | D25 |
| 316 | Other string | L3/L6 | Open | Text | D25 |
| 317 | Other string | L3/L6 | Open | Text | D25 |
| 318 | Other string | L3/L6 | Open | Text | D25 |
| 319 | Other string | L3/L6 | Open | Text | D25 |
| 320 | Other string | L3/L6 | Open | Text | D25 |
| 321 | Other string | L3/L6 | Open | Text | D25 |
| 322 | Other string | L3/L6 | Open | Text | D25 |
| 323 | Other string | L3/L6 | Open | Text | D25 |
| 324 | Other string | L3/L6 | Open | Text | D25 |
| 325 | Other string | L3/L6 | Open | Text | D25 |
| 326 | Other string | L3/L6 | Open | Text | D25 |
| 327 | Other string | L3/L6 | Open | Text | D25 |
| 328 | Other string | L3/L6 | Open | Text | D25 |
| 329 | Other string | L3/L6 | Open | Text | D25 |
| 330 | Other string | L3/L6 | Open | Text | D25 |
| 331 | Other string | L3/L6 | Open | Text | D25 |
| 332 | Other string | L3/L6 | Open | Text | D25 |
| 333 | Other string | L3/L6 | Open | Text | D25 |
| 334 | Other string | L3/L6 | Open | Text | D25 |
| 335 | Other string | L3/L6 | Open | Text | D25 |
| 336 | Other string | L3/L6 | Open | Text | D25 |
| 337 | Other string | L3/L6 | Open | Text | D25 |
| 338 | Other string | L3/L6 | Open | Text | D25 |
| 339 | Other string | L3/L6 | Open | Text | D25 |
| 340 | Other string | L3/L6 | Open | Text | D25 |
| 341 | Other string | L3/L6 | Open | Text | D25 |
| 342 | Other string | L3/L6 | Open | Text | D25 |
| 343 | Other string | L3/L6 | Open | Text | D25 |
| 344 | Other string | L3/L6 | Open | Text | D25 |
| 345 | Other string | L3/L6 | Open | Text | D25 |
| 346 | Other string | L3/L6 | Open | Text | D25 |
| 347 | Other string | L3/L6 | Open | Text | D25 |
| 348 | Other string | L3/L6 | Open | Text | D25 |
| 349 | Other string | L3/L6 | Open | Text | D25 |
| 350 | Other string | L3/L6 | Open | Text | D25 |
| 351 | Other string | L3/L6 | Open | Text | D25 |
| 352 | Other string | L3/L6 | Open | Text | D25 |
| 353 | Other string | L3/L6 | Open | Text | D25 |
| 354 | Other string | L3/L6 | Open | Text | D25 |
| 355 | Other string | L3/L6 | Open | Text | D25 |
| 356 | Other string | L3/L6 | Open | Text | D25 |
| 357 | Other string | L3/L6 | Open | Text | D25 |
| 358 | Other string | L3/L6 | Open | Text | D25 |
| 359 | Other string | L3/L6 | Open | Text | D25 |
| 360 | Other string | L3/L6 | Open | Text | D25 |
| 361 | Other string | L3/L6 | Open | Text | D25 |
| 362 | Other string | L3/L6 | Open | Text | D25 |
| 363 | Other string | L3/L6 | Open | Text | D25 |
| 364 | Other string | L3/L6 | Open | Text | D25 |
| 365 | Other string | L3/L6 | Open | Text | D25 |
| 366 | Other string | L3/L6 | Open | Text | D25 |
| 367 | Other string | L3/L6 | Open | Text | D25 |
| 368 | Other string | L3/L6 | Open | Text | D25 |
| 369 | Other string | L3/L6 | Open | Text | D25 |
| 372 | Other string | L3/L6 | Open | Text | D25 |
| 373 | Other string | L3/L6 | Open | Text | D25 |
| 378 | Other string | L3/L6 | Open | Text | D25 |
| 379 | Other string | L3/L6 | Open | Text | D25 |
| 380 | Other string | L3/L6 | Open | Text | D25 |
| 381 | Other string | L3/L6 | Open | Text | D25 |
| 382 | Other string | L3/L6 | Open | Text | D25 |
| 383 | Other string | L3/L6 | Open | Text | D25 |
| 384 | Other string | L3/L6 | Open | Text | D25 |
| 385 | Other string | L3/L6 | Open | Text | D25 |
| 386 | Other string | L3/L6 | Open | Text | D25 |
| 387 | Other string | L3/L6 | Open | Text | D25 |
| 388 | Other string | L3/L6 | Open | Text | D25 |
| 389 | Other string | L3/L6 | Open | Text | D25 |
| 390 | Other string | L3/L6 | Open | Text | D25 |
| 391 | Other string | L3/L6 | Open | Text | D25 |
| 392 | Other string | L3/L6 | Open | Text | D25 |
| 393 | Other string | L3/L6 | Open | Text | D25 |
| 394 | Other string | L3/L6 | Open | Text | D25 |
| 395 | Other string | L3/L6 | Open | Text | D25 |
| 396 | Other string | L3/L6 | Open | Text | D25 |
| 397 | Other string | L3/L6 | Open | Text | D25 |
| 398 | Other string | L3/L6 | Open | Text | D25 |
| 399 | Other string | L3/L6 | Open | Text | D25 |
| 400 | Other string | L3/L6 | Open | Text | D25 |
| 401 | Other string | L3/L6 | Open | Text | D25 |
| 402 | Other string | L3/L6 | Open | Text | D25 |
| 403 | Other string | L3/L6 | Open | Text | D25 |
| 404 | Other string | L3/L6 | Open | Text | D25 |
| 405 | Other string | L3/L6 | Open | Text | D25 |
| 406 | Other string | L3/L6 | Open | Text | D25 |
| 407 | Other string | L3/L6 | Open | Text | D25 |
| 408 | Other string | L3/L6 | Open | Text | D25 |
| 409 | Other string | L3/L6 | Open | Text | D25 |
| 410 | Other string | L3/L6 | Open | Text | D25 |
| 411 | Other string | L3/L6 | Open | Text | D25 |
| 413 | Other string | L3/L6 | Open | Text | D25 |
| 414 | Other string | L3/L6 | Open | Text | D25 |
| 415 | Other string | L3/L6 | Open | Text | D25 |
| 416 | Other string | L3/L6 | Open | Text | D25 |
| 417 | Other string | L3/L6 | Open | Text | D25 |
| 418 | Other string | L3/L6 | Open | Text | D25 |
| 419 | Other string | L3/L6 | Open | Text | D25 |
| 420 | Other string | L3/L6 | Open | Text | D25 |
| 421 | Other string | L3/L6 | Open | Text | D25 |
| 422 | Other string | L3/L6 | Open | Text | D25 |
| 423 | Other string | L3/L6 | Open | Text | D25 |
| 424 | Other string | L3/L6 | Open | Text | D25 |
| 425 | Other string | L3/L6 | Open | Text | D25 |
| 426 | Other string | L3/L6 | Open | Text | D25 |
| 427 | Other string | L3/L6 | Open | Text | D25 |
| 428 | Other string | L3/L6 | Open | Text | D25 |
| 429 | Other string | L3/L6 | Open | Text | D25 |
| 430 | Other string | L3/L6 | Open | Text | D25 |
| 431 | Other string | L3/L6 | Open | Text | D25 |
| 432 | Other string | L3/L6 | Open | Text | D25 |
| 433 | Other string | L3/L6 | Open | Text | D25 |
| 434 | Other string | L3/L6 | Open | Text | D25 |
| 435 | Other string | L3/L6 | Open | Text | D25 |
| 436 | Other string | L3/L6 | Open | Text | D25 |
| 437 | Other string | L3/L6 | Open | Text | D25 |
| 438 | Other string | L3/L6 | Open | Text | D25 |
| 439 | Other string | L3/L6 | Open | Text | D25 |
| 440 | Other string | L3/L6 | Open | Text | D25 |
| 441 | Other string | L3/L6 | Open | Text | D25 |
| 442 | Other string | L3/L6 | Open | Text | D25 |
| 443 | Other string | L3/L6 | Open | Text | D25 |
| 451 | Other string | L3/L6 | Open | Text | D25 |
| 452 | Other string | L3/L6 | Open | Text | D25 |
| 453 | Other string | L3/L6 | Open | Text | D25 |
| 454 | Other string | L3/L6 | Open | Text | D25 |
| 455 | Other string | L3/L6 | Open | Text | D25 |
| 456 | Other string | L3/L6 | Open | Text | D25 |
| 457 | Other string | L3/L6 | Open | Text | D25 |
| 458 | Other string | L3/L6 | Open | Text | D25 |
| 459 | Other string | L3/L6 | Open | Text | D25 |
| 460 | Other string | L3/L6 | Open | Text | D25 |
| 461 | Other string | L3/L6 | Open | Text | D25 |
| 462 | Other string | L3/L6 | Open | Text | D25 |
| 463 | Other string | L3/L6 | Open | Text | D25 |
| 464 | Other string | L3/L6 | Open | Text | D25 |
| 465 | Other string | L3/L6 | Open | Text | D25 |
| 466 | Other string | L3/L6 | Open | Text | D25 |
| 467 | Other string | L3/L6 | Open | Text | D25 |
| 468 | Other string | L3/L6 | Open | Text | D25 |
| 469 | Other string | L3/L6 | Open | Text | D25 |
| 470 | Other string | L3/L6 | Open | Text | D25 |
| 471 | Other string | L3/L6 | Open | Text | D25 |
| 472 | Other string | L3/L6 | Open | Text | D25 |
| 473 | Other string | L3/L6 | Open | Text | D25 |
| 474 | Other string | L3/L6 | Open | Text | D25 |
| 475 | Other string | L3/L6 | Open | Text | D25 |
| 476 | Other string | L3/L6 | Open | Text | D25 |
| 477 | Other string | L3/L6 | Open | Text | D25 |
| 478 | Other string | L3/L6 | Open | Text | D25 |
| 479 | Other string | L3/L6 | Open | Text | D25 |
| 480 | Other string | L3/L6 | Open | Text | D25 |
| 481 | Other string | L3/L6 | Open | Text | D25 |
| 482 | Other string | L3/L6 | Open | Text | D25 |
| 483 | Other string | L3/L6 | Open | Text | D25 |
| 484 | Other string | L3/L6 | Open | Text | D25 |
| 485 | Other string | L3/L6 | Open | Text | D25 |
| 486 | Other string | L3/L6 | Open | Text | D25 |
| 487 | Other string | L3/L6 | Open | Text | D25 |
| 488 | Other string | L3/L6 | Open | Text | D25 |
| 489 | Other string | L3/L6 | Open | Text | D25 |
| 490 | Other string | L3/L6 | Open | Text | D25 |
| 491 | Other string | L3/L6 | Open | Text | D25 |
| 492 | Other string | L3/L6 | Open | Text | D25 |
| 493 | Other string | L3/L6 | Open | Text | D25 |
| 494 | Other string | L3/L6 | Open | Text | D25 |
| 495 | Other string | L3/L6 | Open | Text | D25 |
| 496 | Other string | L3/L6 | Open | Text | D25 |
| 497 | Other string | L3/L6 | Open | Text | D25 |
| 498 | Other string | L3/L6 | Open | Text | D25 |
| 499 | Other string | L3/L6 | Open | Text | D25 |
| 500 | Other string | L3/L6 | Open | Text | D25 |
| 501 | Other string | L3/L6 | Open | Text | D25 |
| 502 | Other string | L3/L6 | Open | Text | D25 |
| 503 | Other string | L3/L6 | Open | Text | D25 |
| 504 | Other string | L3/L6 | Open | Text | D25 |
| 505 | Other string | L3/L6 | Open | Text | D25 |
| 506 | Other string | L3/L6 | Open | Text | D25 |
| 507 | Other string | L3/L6 | Open | Text | D25 |
| 508 | Other string | L3/L6 | Open | Text | D25 |
| 509 | Other string | L3/L6 | Open | Text | D25 |
| 510 | Other string | L3/L6 | Open | Text | D25 |
| 511 | Other string | L3/L6 | Open | Text | D25 |
| 512 | Other string | L3/L6 | Open | Text | D25 |
| 513 | Other string | L3/L6 | Open | Text | D25 |
| 514 | Other string | L3/L6 | Open | Text | D25 |
| 515 | Other string | L3/L6 | Open | Text | D25 |
| 516 | Other string | L3/L6 | Open | Text | D25 |
| 517 | Other string | L3/L6 | Open | Text | D25 |
| 518 | Other string | L3/L6 | Open | Text | D25 |
| 519 | Other string | L3/L6 | Open | Text | D25 |
| 520 | Other string | L3/L6 | Open | Text | D25 |
| 521 | Other string | L3/L6 | Open | Text | D25 |
| 522 | Other string | L3/L6 | Open | Text | D25 |
| 523 | Other string | L3/L6 | Open | Text | D25 |
| 524 | Other string | L3/L6 | Open | Text | D25 |
| 525 | Other string | L3/L6 | Open | Text | D25 |
| 526 | Other string | L3/L6 | Open | Text | D25 |
| 527 | Other string | L3/L6 | Open | Text | D25 |
| 528 | Other string | L3/L6 | Open | Text | D25 |
| 529 | Other string | L3/L6 | Open | Text | D25 |
| 530 | Other string | L3/L6 | Open | Text | D25 |
| 531 | Other string | L3/L6 | Open | Text | D25 |
| 532 | Other string | L3/L6 | Open | Text | D25 |
| 533 | Other string | L3/L6 | Open | Text | D25 |
| 534 | Other string | L3/L6 | Open | Text | D25 |
| 535 | Other string | L3/L6 | Open | Text | D25 |
| 536 | Other string | L3/L6 | Open | Text | D25 |
| 537 | Other string | L3/L6 | Open | Text | D25 |
| 538 | Other string | L3/L6 | Open | Text | D25 |
| 539 | Other string | L3/L6 | Open | Text | D25 |
| 540 | Other string | L3/L6 | Open | Text | D25 |
| 541 | Other string | L3/L6 | Open | Text | D25 |
| 542 | Other string | L3/L6 | Open | Text | D25 |
| 543 | Other string | L3/L6 | Open | Text | D25 |
| 544 | Other string | L3/L6 | Open | Text | D25 |
| 545 | Other string | L3/L6 | Open | Text | D25 |
| 546 | Other string | L3/L6 | Open | Text | D25 |
| 547 | Other string | L3/L6 | Open | Text | D25 |
| 548 | Other string | L3/L6 | Open | Text | D25 |
| 549 | Other string | L3/L6 | Open | Text | D25 |
| 550 | Other string | L3/L6 | Open | Text | D25 |
| 551 | Other string | L3/L6 | Open | Text | D25 |
| 552 | Other string | L3/L6 | Open | Text | D25 |
| 553 | Other string | L3/L6 | Open | Text | D25 |
| 554 | Other string | L3/L6 | Open | Text | D25 |
| 555 | Other string | L3/L6 | Open | Text | D25 |
| 556 | Other string | L3/L6 | Open | Text | D25 |
| 557 | Other string | L3/L6 | Open | Text | D25 |
| 558 | Other string | L3/L6 | Open | Text | D25 |
| 559 | Other string | L3/L6 | Open | Text | D25 |
| 560 | Other string | L3/L6 | Open | Text | D25 |
| 561 | Other string | L3/L6 | Open | Text | D25 |
| 562 | Other string | L3/L6 | Open | Text | D25 |
| 563 | Other string | L3/L6 | Open | Text | D25 |
| 564 | Other string | L3/L6 | Open | Text | D25 |
| 565 | Other string | L3/L6 | Open | Text | D25 |
| 566 | Other string | L3/L6 | Open | Text | D25 |
| 567 | Other string | L3/L6 | Open | Text | D25 |
| 568 | Other string | L3/L6 | Open | Text | D25 |
| 569 | Other string | L3/L6 | Open | Text | D25 |
| 570 | Other string | L3/L6 | Open | Text | D25 |
| 571 | Other string | L3/L6 | Open | Text | D25 |
| 572 | Other string | L3/L6 | Open | Text | D25 |
| 573 | Other string | L3/L6 | Open | Text | D25 |
| 574 | Other string | L3/L6 | Open | Text | D25 |
| 575 | Other string | L3/L6 | Open | Text | D25 |
| 576 | Other string | L3/L6 | Open | Text | D25 |
| 577 | Other string | L3/L6 | Open | Text | D25 |
| 578 | Other string | L3/L6 | Open | Text | D25 |
| 579 | Other string | L3/L6 | Open | Text | D25 |
| 580 | Other string | L3/L6 | Open | Text | D25 |
| 581 | Other string | L3/L6 | Open | Text | D25 |
| 582 | Other string | L3/L6 | Open | Text | D25 |
| 583 | Other string | L3/L6 | Open | Text | D25 |
| 584 | Other string | L3/L6 | Open | Text | D25 |
| 585 | Other string | L3/L6 | Open | Text | D25 |
| 586 | Other string | L3/L6 | Open | Text | D25 |
| 587 | Other string | L3/L6 | Open | Text | D25 |
| 588 | Other string | L3/L6 | Open | Text | D25 |
| 589 | Other string | L3/L6 | Open | Text | D25 |
| 590 | Other string | L3/L6 | Open | Text | D25 |
| 591 | Other string | L3/L6 | Open | Text | D25 |
| 592 | Other string | L3/L6 | Open | Text | D25 |
| 593 | Other string | L3/L6 | Open | Text | D25 |
| 594 | Other string | L3/L6 | Open | Text | D25 |
| 595 | Other string | L3/L6 | Open | Text | D25 |
| 596 | Other string | L3/L6 | Open | Text | D25 |
| 597 | Other string | L3/L6 | Open | Text | D25 |
| 598 | Other string | L3/L6 | Open | Text | D25 |
| 599 | Other string | L3/L6 | Open | Text | D25 |
| 600 | Other string | L3/L6 | Open | Text | D25 |
| 601 | Other string | L3/L6 | Open | Text | D25 |
| 602 | Other string | L3/L6 | Open | Text | D25 |
| 603 | Other string | L3/L6 | Open | Text | D25 |
| 604 | Other string | L3/L6 | Open | Text | D25 |
| 605 | Other string | L3/L6 | Open | Text | D25 |
| 608 | Other string | L3/L6 | Open | Text | D25 |
| 611 | Other string | L3/L6 | Open | Text | D25 |
| 612 | Other string | L3/L6 | Open | Text | D25 |
| 613 | Other string | L3/L6 | Open | Text | D25 |
| 614 | Other string | L3/L6 | Open | Text | D25 |
| 615 | Other string | L3/L6 | Open | Text | D25 |
| 616 | Other string | L3/L6 | Open | Text | D25 |
| 617 | Other string | L3/L6 | Open | Text | D25 |
| 619 | Other string | L3/L6 | Open | Text | D25 |
| 627 | Other string | L3/L6 | Open | Text | D25 |
| 630 | Other string | L3/L6 | Open | Text | D25 |
| 633 | Other string | L3/L6 | Open | Text | D25 |
| 636 | Other string | L3/L6 | Open | Text | D25 |
| 639 | Other string | L3/L6 | Open | Text | D25 |
| 642 | Other string | L3/L6 | Open | Text | D25 |
| 645 | Other string | L3/L6 | Open | Text | D25 |
| 648 | Other string | L3/L6 | Open | Text | D25 |
| 651 | Other string | L3/L6 | Open | Text | D25 |
| 654 | Other string | L3/L6 | Open | Text | D25 |
| 657 | Other string | L3/L6 | Open | Text | D25 |
| 660 | Other string | L3/L6 | Open | Text | D25 |
| 663 | Other string | L3/L6 | Open | Text | D25 |
| 666 | Other string | L3/L6 | Open | Text | D25 |
| 669 | Other string | L3/L6 | Open | Text | D25 |
| 672 | Other string | L3/L6 | Open | Text | D25 |
| 675 | Other string | L3/L6 | Open | Text | D25 |
| 678 | Other string | L3/L6 | Open | Text | D25 |
| 681 | Other string | L3/L6 | Open | Text | D25 |
| 684 | Other string | L3/L6 | Open | Text | D25 |
| 687 | Other string | L3/L6 | Open | Text | D25 |
| 690 | Other string | L3/L6 | Open | Text | D25 |
| 693 | Other string | L3/L6 | Open | Text | D25 |
| 696 | Other string | L3/L6 | Open | Text | D25 |
| 699 | Other string | L3/L6 | Open | Text | D25 |
| 702 | Other string | L3/L6 | Open | Text | D25 |
| 705 | Other string | L3/L6 | Open | Text | D25 |
| 708 | Other string | L3/L6 | Open | Text | D25 |
| 711 | Other string | L3/L6 | Open | Text | D25 |
| 714 | Other string | L3/L6 | Open | Text | D25 |
| 717 | Other string | L3/L6 | Open | Text | D25 |
| 720 | Other string | L3/L6 | Open | Text | D25 |
| 723 | Other string | L3/L6 | Open | Text | D25 |
| 726 | Other string | L3/L6 | Open | Text | D25 |
| 729 | Other string | L3/L6 | Open | Text | D25 |
| 732 | Other string | L3/L6 | Open | Text | D25 |
| 735 | Other string | L3/L6 | Open | Text | D25 |
| 738 | Other string | L3/L6 | Open | Text | D25 |
| 741 | Other string | L3/L6 | Open | Text | D25 |
| 744 | Other string | L3/L6 | Open | Text | D25 |
| 747 | Other string | L3/L6 | Open | Text | D25 |
| 750 | Other string | L3/L6 | Open | Text | D25 |
| 779 | Other string | L3/L6 | Open | Text | D25 |
| 780 | Other string | L3/L6 | Open | Text | D25 |
| 781 | Other string | L3/L6 | Open | Text | D25 |
| 782 | Other string | L3/L6 | Open | Text | D25 |
| 783 | Other string | L3/L6 | Open | Text | D25 |
| 784 | Other string | L3/L6 | Open | Text | D25 |
| 785 | Other string | L3/L6 | Open | Text | D25 |
| 786 | Other string | L3/L6 | Open | Text | D25 |
| 787 | Other string | L3/L6 | Open | Text | D25 |
| 788 | Other string | L3/L6 | Open | Text | D25 |
| 789 | Other string | L3/L6 | Open | Text | D25 |
| 790 | Other string | L3/L6 | Open | Text | D25 |
| 791 | Other string | L3/L6 | Open | Text | D25 |
| 798 | Other string | L3/L6 | Open | Text | D25 |
| 799 | Other string | L3/L6 | Open | Text | D25 |
| 800 | Other string | L3/L6 | Open | Text | D25 |
| 801 | Other string | L3/L6 | Open | Text | D25 |
| 802 | Other string | L3/L6 | Open | Text | D25 |
| 803 | Other string | L3/L6 | Open | Text | D25 |
| 804 | Other string | L3/L6 | Open | Text | D25 |
| 805 | Other string | L3/L6 | Open | Text | D25 |
| 806 | Other string | L3/L6 | Open | Text | D25 |
| 807 | Other string | L3/L6 | Open | Text | D25 |
| 808 | Other string | L3/L6 | Open | Text | D25 |
| 809 | Other string | L3/L6 | Open | Text | D25 |
| 811 | Other string | L3/L6 | Open | Text | D25 |
| 812 | Other string | L3/L6 | Open | Text | D25 |
| 813 | Other string | L3/L6 | Open | Text | D25 |
| 814 | Other string | L3/L6 | Open | Text | D25 |
| 815 | Other string | L3/L6 | Open | Text | D25 |
| 818 | Other string | L3/L6 | Open | Text | D25 |
| 819 | Other string | L3/L6 | Open | Text | D25 |
| 820 | Other string | L3/L6 | Open | Text | D25 |
| 821 | Other string | L3/L6 | Open | Text | D25 |
| 822 | Other string | L3/L6 | Open | Text | D25 |
| 823 | Other string | L3/L6 | Open | Text | D25 |
| 824 | Other string | L3/L6 | Open | Text | D25 |
| 825 | Other string | L3/L6 | Open | Text | D25 |
| 826 | Other string | L3/L6 | Open | Text | D25 |
| 827 | Other string | L3/L6 | Open | Text | D25 |
| 828 | Other string | L3/L6 | Open | Text | D25 |
| 829 | Other string | L3/L6 | Open | Text | D25 |
| 830 | Other string | L3/L6 | Open | Text | D25 |
| 831 | Other string | L3/L6 | Open | Text | D25 |
| 832 | Other string | L3/L6 | Open | Text | D25 |
| 833 | Other string | L3/L6 | Open | Text | D25 |
| 834 | Other string | L3/L6 | Open | Text | D25 |
| 835 | Other string | L3/L6 | Open | Text | D25 |
| 836 | Other string | L3/L6 | Open | Text | D25 |
| 837 | Other string | L3/L6 | Open | Text | D25 |
| 838 | Other string | L3/L6 | Open | Text | D25 |
| 839 | Other string | L3/L6 | Open | Text | D25 |
| 840 | Other string | L3/L6 | Open | Text | D25 |
| 841 | Other string | L3/L6 | Open | Text | D25 |
| 842 | Other string | L3/L6 | Open | Text | D25 |
| 843 | Other string | L3/L6 | Open | Text | D25 |
| 844 | Other string | L3/L6 | Open | Text | D25 |
| 845 | Other string | L3/L6 | Open | Text | D25 |
| 846 | Other string | L3/L6 | Open | Text | D25 |
| 847 | Other string | L3/L6 | Open | Text | D25 |
| 848 | Other string | L3/L6 | Open | Text | D25 |
| 849 | Other string | L3/L6 | Open | Text | D25 |
| 850 | Other string | L3/L6 | Open | Text | D25 |
| 851 | Other string | L3/L6 | Open | Text | D25 |
| 852 | Other string | L3/L6 | Open | Text | D25 |
| 853 | Other string | L3/L6 | Open | Text | D25 |
| 854 | Other string | L3/L6 | Open | Text | D25 |
| 855 | Other string | L3/L6 | Open | Text | D25 |
| 856 | Other string | L3/L6 | Open | Text | D25 |
| 859 | Other string | L3/L6 | Open | Text | D25 |
| 860 | Other string | L3/L6 | Open | Text | D25 |
| 861 | Other string | L3/L6 | Open | Text | D25 |
| 862 | Other string | L3/L6 | Open | Text | D25 |
| 863 | Other string | L3/L6 | Open | Text | D25 |
| 864 | Other string | L3/L6 | Open | Text | D25 |
| 865 | Other string | L3/L6 | Open | Text | D25 |
| 866 | Other string | L3/L6 | Open | Text | D25 |
| 867 | Other string | L3/L6 | Open | Text | D25 |
| 868 | Other string | L3/L6 | Open | Text | D25 |
| 869 | Other string | L3/L6 | Open | Text | D25 |
| 870 | Other string | L3/L6 | Open | Text | D25 |
| 871 | Other string | L3/L6 | Open | Text | D25 |
| 872 | Other string | L3/L6 | Open | Text | D25 |
| 873 | Other string | L3/L6 | Open | Text | D25 |
| 874 | Other string | L3/L6 | Open | Text | D25 |
| 875 | Other string | L3/L6 | Open | Text | D25 |
| 876 | Other string | L3/L6 | Open | Text | D25 |
| 877 | Other string | L3/L6 | Open | Text | D25 |
| 878 | Other string | L3/L6 | Open | Text | D25 |
| 879 | Other string | L3/L6 | Open | Text | D25 |
| 880 | Other string | L3/L6 | Open | Text | D25 |
| 881 | Other string | L3/L6 | Open | Text | D25 |
| 882 | Other string | L3/L6 | Open | Text | D25 |
| 883 | Other string | L3/L6 | Open | Text | D25 |
| 884 | Other string | L3/L6 | Open | Text | D25 |
| 885 | Other string | L3/L6 | Open | Text | D25 |
| 886 | Other string | L3/L6 | Open | Text | D25 |
| 887 | Other string | L3/L6 | Open | Text | D25 |
| 888 | Other string | L3/L6 | Open | Text | D25 |
| 889 | Other string | L3/L6 | Open | Text | D25 |
| 890 | Other string | L3/L6 | Open | Text | D25 |
| 893 | Other string | L3/L6 | Open | Text | D25 |
| 894 | Other string | L3/L6 | Open | Text | D25 |
| 895 | Other string | L3/L6 | Open | Text | D25 |
| 896 | Other string | L3/L6 | Open | Text | D25 |
| 897 | Other string | L3/L6 | Open | Text | D25 |
| 898 | Other string | L3/L6 | Open | Text | D25 |
| 899 | Other string | L3/L6 | Open | Text | D25 |
| 902 | Other string | L3/L6 | Open | Text | D25 |
| 903 | Other string | L3/L6 | Open | Text | D25 |
| 905 | Other string | L3/L6 | Open | Text | D25 |
| 907 | Other string | L3/L6 | Open | Text | D25 |
| 912 | Other string | L3/L6 | Open | Text | D25 |
| 913 | Other string | L3/L6 | Open | Text | D25 |
| 914 | Other string | L3/L6 | Open | Text | D25 |
| 915 | Other string | L3/L6 | Open | Text | D25 |
| 916 | Other string | L3/L6 | Open | Text | D25 |
| 917 | Other string | L3/L6 | Open | Text | D25 |
| 918 | Other string | L3/L6 | Open | Text | D25 |
| 919 | Other string | L3/L6 | Open | Text | D25 |
| 920 | Other string | L3/L6 | Open | Text | D25 |
| 921 | Other string | L3/L6 | Open | Text | D25 |
| 922 | Other string | L3/L6 | Open | Text | D25 |
| 923 | Other string | L3/L6 | Open | Text | D25 |
| 924 | Other string | L3/L6 | Open | Text | D25 |
| 925 | Other string | L3/L6 | Open | Text | D25 |
| 926 | Other string | L3/L6 | Open | Text | D25 |
| 927 | Other string | L3/L6 | Open | Text | D25 |
| 928 | Other string | L3/L6 | Open | Text | D25 |
| 929 | Other string | L3/L6 | Open | Text | D25 |
| 930 | Other string | L3/L6 | Open | Text | D25 |
| 931 | Other string | L3/L6 | Open | Text | D25 |
| 932 | Other string | L3/L6 | Open | Text | D25 |
| 933 | Other string | L3/L6 | Open | Text | D25 |
| 936 | Other string | L3/L6 | Open | Text | D25 |
| 937 | Other string | L3/L6 | Open | Text | D25 |
| 938 | Other string | L3/L6 | Open | Text | D25 |
| 939 | Other string | L3/L6 | Open | Text | D25 |
| 940 | Other string | L3/L6 | Open | Text | D25 |
| 941 | Other string | L3/L6 | Open | Text | D25 |
| 942 | Other string | L3/L6 | Open | Text | D25 |
| 943 | Other string | L3/L6 | Open | Text | D25 |
| 944 | Other string | L3/L6 | Open | Text | D25 |
| 946 | Other string | L3/L6 | Open | Text | D25 |
| 947 | Other string | L3/L6 | Open | Text | D25 |
| 948 | Other string | L3/L6 | Open | Text | D25 |
| 949 | Other string | L3/L6 | Open | Text | D25 |
| 950 | Other string | L3/L6 | Open | Text | D25 |
| 951 | Other string | L3/L6 | Open | Text | D25 |
| 952 | Other string | L3/L6 | Open | Text | D25 |
| 953 | Other string | L3/L6 | Open | Text | D25 |
| 954 | Other string | L3/L6 | Open | Text | D25 |
| 955 | Other string | L3/L6 | Open | Text | D25 |
| 957 | Other string | L3/L6 | Open | Text | D25 |
| 958 | Other string | L3/L6 | Open | Text | D25 |
| 959 | Other string | L3/L6 | Open | Text | D25 |
| 960 | Other string | L3/L6 | Open | Text | D25 |
| 961 | Other string | L3/L6 | Open | Text | D25 |
| 962 | Other string | L3/L6 | Open | Text | D25 |
| 963 | Other string | L3/L6 | Open | Text | D25 |
| 964 | Other string | L3/L6 | Open | Text | D25 |
| 965 | Other string | L3/L6 | Open | Text | D25 |
| 966 | Other string | L3/L6 | Open | Text | D25 |
| 967 | Other string | L3/L6 | Open | Text | D25 |
| 968 | Other string | L3/L6 | Open | Text | D25 |
| 969 | Other string | L3/L6 | Open | Text | D25 |
| 970 | Other string | L3/L6 | Open | Text | D25 |
| 971 | Other string | L3/L6 | Open | Text | D25 |
| 972 | Other string | L3/L6 | Open | Text | D25 |
| 973 | Other string | L3/L6 | Open | Text | D25 |
| 974 | Other string | L3/L6 | Open | Text | D25 |
| 975 | Other string | L3/L6 | Open | Text | D25 |
| 976 | Other string | L3/L6 | Open | Text | D25 |
| 977 | Other string | L3/L6 | Open | Text | D25 |
| 978 | Other string | L3/L6 | Open | Text | D25 |
| 979 | Other string | L3/L6 | Open | Text | D25 |
| 980 | Other string | L3/L6 | Open | Text | D25 |
| 981 | Other string | L3/L6 | Open | Text | D25 |
| 982 | Other string | L3/L6 | Open | Text | D25 |
| 983 | Other string | L3/L6 | Open | Text | D25 |
| 984 | Other string | L3/L6 | Open | Text | D25 |
| 985 | Other string | L3/L6 | Open | Text | D25 |
| 986 | Other string | L3/L6 | Open | Text | D25 |
| 987 | Other string | L3/L6 | Open | Text | D25 |
| 988 | Other string | L3/L6 | Open | Text | D25 |
| 989 | Other string | L3/L6 | Open | Text | D25 |
| 990 | Other string | L3/L6 | Open | Text | D25 |
| 991 | Other string | L3/L6 | Open | Text | D25 |
| 992 | Other string | L3/L6 | Open | Text | D25 |
| 993 | Other string | L3/L6 | Open | Text | D25 |
| 994 | Other string | L3/L6 | Open | Text | D25 |
| 995 | Other string | L3/L6 | Open | Text | D25 |
| 996 | Other string | L3/L6 | Open | Text | D25 |
| 997 | Other string | L3/L6 | Open | Text | D25 |
| 998 | Other string | L3/L6 | Open | Text | D25 |
| 999 | Other string | L3/L6 | Open | Text | D25 |
| 1000 | Other string | L3/L6 | Open | Text | D25 |
| 1001 | Other string | L3/L6 | Open | Text | D25 |
| 1002 | Other string | L3/L6 | Open | Text | D25 |
| 1003 | Other string | L3/L6 | Open | Text | D25 |
| 1004 | Other string | L3/L6 | Open | Text | D25 |
| 1005 | Other string | L3/L6 | Open | Text | D25 |
| 1006 | Other string | L3/L6 | Open | Text | D25 |
| 1007 | Other string | L3/L6 | Open | Text | D25 |
| 1008 | Other string | L3/L6 | Open | Text | D25 |
| 1009 | Other string | L3/L6 | Open | Text | D25 |
| 1010 | Other string | L3/L6 | Open | Text | D25 |
| 1011 | Other string | L3/L6 | Open | Text | D25 |
| 1012 | Other string | L3/L6 | Open | Text | D25 |
| 1013 | Other string | L3/L6 | Open | Text | D25 |
| 1014 | Other string | L3/L6 | Open | Text | D25 |
| 1017 | Other string | L3/L6 | Open | Text | D25 |
| 1018 | Other string | L3/L6 | Open | Text | D25 |
| 1019 | Other string | L3/L6 | Open | Text | D25 |
| 1020 | Other string | L3/L6 | Open | Text | D25 |
| 1021 | Other string | L3/L6 | Open | Text | D25 |
| 1023 | Other string | L3/L6 | Open | Text | D25 |
| 1024 | Other string | L3/L6 | Open | Text | D25 |
| 1026 | Other string | L3/L6 | Open | Text | D25 |
| 1027 | Other string | L3/L6 | Open | Text | D25 |
| 1028 | Other string | L3/L6 | Open | Text | D25 |
| 1029 | Other string | L3/L6 | Open | Text | D25 |
| 1030 | Other string | L3/L6 | Open | Text | D25 |
| 1031 | Other string | L3/L6 | Open | Text | D25 |
| 1032 | Other string | L3/L6 | Open | Text | D25 |
| 1033 | Other string | L3/L6 | Open | Text | D25 |
| 1034 | Other string | L3/L6 | Open | Text | D25 |
| 1035 | Other string | L3/L6 | Open | Text | D25 |
| 1036 | Other string | L3/L6 | Open | Text | D25 |
| 1037 | Other string | L3/L6 | Open | Text | D25 |
| 1040 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1041 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1042 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1043 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1044 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1045 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1046 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1047 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1048 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1049 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1050 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1051 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1052 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1053 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1054 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1055 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1056 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1057 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1058 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1059 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1060 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1061 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1062 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1063 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1064 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1065 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1066 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1067 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1068 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1069 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1070 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1071 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1072 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1073 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1074 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1075 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1076 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1077 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1078 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1079 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1080 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1081 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1082 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1083 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1084 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1085 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1086 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1087 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1088 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1089 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1090 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1091 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1092 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1093 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1094 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1095 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1096 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1097 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1098 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1099 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1100 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1101 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1102 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1103 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1104 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1105 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1106 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1107 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1108 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1109 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1110 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1111 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1112 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1113 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1114 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1115 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1116 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1117 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1118 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1119 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1120 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1121 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1122 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1123 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1124 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1125 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1126 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1127 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1128 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1129 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1130 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1131 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1132 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1133 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1134 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1135 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1136 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1137 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1138 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1139 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1140 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1141 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1142 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1143 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1144 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1145 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1146 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1147 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1148 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1149 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1150 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1151 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1152 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1153 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1154 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1155 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1156 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1157 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1158 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1159 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1160 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1161 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1162 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1163 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1164 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1165 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1166 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1167 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1168 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1169 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1170 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1171 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1172 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1173 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1174 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1175 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1176 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1177 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1178 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1179 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1180 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1181 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1182 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1183 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1184 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1185 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1186 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1187 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1188 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1189 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1190 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1191 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1192 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1193 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1194 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1195 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1196 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1197 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1198 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1199 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1200 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1201 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1202 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1203 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1204 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1205 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1206 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1207 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1208 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1209 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1210 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1211 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1212 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1213 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1214 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1215 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1216 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1217 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1218 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1219 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1220 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1221 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1222 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1223 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1224 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1225 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1226 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1227 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1228 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1229 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1230 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1231 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1232 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1233 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1234 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1235 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1236 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1237 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1238 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1239 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1240 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1241 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1242 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1243 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1244 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1245 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1246 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1247 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1248 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1249 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1250 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1251 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1252 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1253 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1254 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1255 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1256 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1257 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1258 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1259 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1260 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1261 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1262 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1263 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1264 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1265 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1266 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1267 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1268 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1269 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1270 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1271 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1272 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1273 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1274 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1275 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1276 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1277 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1278 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1279 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1280 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1281 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1282 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1283 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1284 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1285 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1286 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1287 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1288 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1289 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1290 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1291 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1292 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1293 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1294 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1295 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1296 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1297 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1298 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1299 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1300 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1301 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1302 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1303 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1304 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1305 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1306 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1307 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1308 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1309 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1310 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1311 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1312 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1313 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1314 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1315 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1316 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1317 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1318 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1319 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1320 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1321 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1322 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1323 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1324 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1325 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1326 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1327 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1328 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1329 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1330 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1331 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1332 | Character name | L3/L6 | Open | Text | D25, H3/D10 |
| 1335 | Ammo name | L3/L6 | Open | Text | D25, D2 |
| 1336 | Ammo name | L3/L6 | Open | Text | D25, D2 |
| 1337 | Ammo name | L3/L6 | Open | Text | D25, D2 |
| 1338 | Ammo name | L3/L6 | Open | Text | D25, D2 |
| 1339 | Ammo name | L3/L6 | Open | Text | D25, D2 |
| 1340 | Ammo name | L3/L6 | Open | Text | D25, D2 |
| 1341 | Ammo name | L3/L6 | Open | Text | D25, D2 |
| 1342 | Ammo name | L3/L6 | Open | Text | D25, D2 |
| 1343 | Ammo name | L3/L6 | Open | Text | D25, D2 |
| 1344 | Ammo name | L3/L6 | Open | Text | D25, D2 |
| 1345 | Ammo name | L3/L6 | Open | Text | D25, D2 |
| 1347 | Other string | L3/L6 | Open | Text | D25 |
| 1348 | Other string | L3/L6 | Open | Text | D25 |
| 1349 | Other string | L3/L6 | Open | Text | D25 |
| 1350 | Other string | L3/L6 | Open | Text | D25 |
| 1351 | Other string | L3/L6 | Open | Text | D25 |
| 1353 | Other string | L3/L6 | Open | Text | D25 |
| 1355 | Other string | L3/L6 | Open | Text | D25 |
| 1356 | Other string | L3/L6 | Open | Text | D25 |
| 1357 | Other string | L3/L6 | Open | Text | D25 |
| 1358 | Other string | L3/L6 | Open | Text | D25 |
| 1359 | Other string | L3/L6 | Open | Text | D25 |
| 1361 | Skin name | L3/L6 | Open | Text | D25, M3 |
| 1362 | Skin name | L3/L6 | Open | Text | D25, M3 |
| 1363 | Skin name | L3/L6 | Open | Text | D25, M3 |
| 1364 | Skin name | L3/L6 | Open | Text | D25, M3 |
| 1365 | Skin name | L3/L6 | Open | Text | D25, M3 |
| 1367 | Skin name | L3/L6 | Open | Text | D25, M3 |
| 1368 | Skin name | L3/L6 | Open | Text | D25, M3 |
| 1369 | Skin name | L3/L6 | Open | Text | D25, M3 |
| 1370 | Skin name | L3/L6 | Open | Text | D25, M3 |
| 1371 | Skin name | L3/L6 | Open | Text | D25, M3 |
| 1373 | Other string | L3/L6 | Open | Text | D25 |
| 1374 | Other string | L3/L6 | Open | Text | D25 |
| 1377 | Other string | L3/L6 | Open | Text | D25 |
| 1378 | Other string | L3/L6 | Open | Text | D25 |
| 1379 | Other string | L3/L6 | Open | Text | D25 |
| 1380 | Other string | L3/L6 | Open | Text | D25 |
| 1381 | Other string | L3/L6 | Open | Text | D25 |

## Equipment, characters and UI tables

All 46 gun display references, 11 ammo names, 293 character names and 10 MP
skin names were checked case-insensitively against the base string keys.
Ammo, character and MP skin references all resolved. 34 gun references
resolved. The 12 gun references on lines 46–57 are absent from both base
string tables. Their fallback and user-facing roster placement are PAR-D1/D25
acceptance cases.

The five officer/deathmatch UI tables each contain `Buttons`, `Indicators`
and `Menu`. The `Menu` block has a column heading on its opening-brace line.
Its repeated menu/slot pairs represent separate context rows and remain
indexed. These five tables directly describe the command graph (625 rows),
including menus, branches, context/selection state and dialog cues.

| Source | Records | Phase | Status | Test | PAR |
|---|---|---|---|---|---|
| `AbandonedGOTY.zip: data/missioncharacters.dat` | 7 | L3/L6 | Open | Character | H3/D10 |
| `CivilUnrest.zip: Data/missioncharacters.dat` | 16 signatures on 15 lines, two on line 8 | L3/L6 | Open | Character | H3/D10 |
| `MissionUGOTY.zip: data/missioncharacters.dat` | 6 | L3/L6 | Open | Character | H3/D10 |
| `MissionZGOTY.zip: data/missioncharacters.dat` | 5 | L3/L6 | Open | Character | H3/D10 |
| Commander Pack: mod guns/items/ammo/strings | 21 / 21 / 4+4+4 / 45 | L3/L6 | Open | Mod | D21 |
| M79: mod guns/items/ammo/strings | 1 / 1 / 2+0+0 / 2 | L3/L6 | Open | Mod | D21 |
| Tier One Pack: mod guns/items/ammo/strings | 13 / 13 / 8+6+6 / 26 | L3/L6 | Open | Mod | D21 |
| Classic Gunshots: equipment/string archive listing | Zero matching overrides | L3/L6 | Open | Mod | D21 |

AbandonedGOTY and CivilUnrest each have a second opening brace and one
closing brace. PAR-R5d must pin the original tolerance and validate the
record boundaries before adopting those rows in gameplay. In the mod
rows, ammo counts are in `AmmoDefs`, `AmmoVsBody`, `AmmoVsMaterials` order.


### guns.dat

| Line | Block | Record | Phase | Status | Test | PAR |
|---:|---|---|---|---|---|---|
| 41 | `Guns` | `m4` | L2/L3/L6 | Open | Gun | D1 |
| 42 | `Guns` | `mp5` | L2/L3/L6 | Open | Gun | D1 |
| 43 | `Guns` | `mp5s` | L2/L3/L6 | Open | Gun | D1 |
| 44 | `Guns` | `1911` | L2/L3/L6 | Open | Gun | D1 |
| 45 | `Guns` | `benelli` | L2/L3/L6 | Open | Gun | D1 |
| 46 | `Guns` | `Glock_hip` | L2/L3/L6 | Open | Gun | D1 |
| 47 | `Guns` | `Glock_shld` | L2/L3/L6 | Open | Gun | D1 |
| 48 | `Guns` | `Glock_ankle` | L2/L3/L6 | Open | Gun | D1 |
| 49 | `Guns` | `AK47` | L2/L3/L6 | Open | Gun | D1 |
| 50 | `Guns` | `UZI` | L2/L3/L6 | Open | Gun | D1 |
| 51 | `Guns` | `AR15` | L2/L3/L6 | Open | Gun | D1 |
| 52 | `Guns` | `CZ75` | L2/L3/L6 | Open | Gun | D1 |
| 53 | `Guns` | `Scorpion` | L2/L3/L6 | Open | Gun | D1 |
| 54 | `Guns` | `AUG` | L2/L3/L6 | Open | Gun | D1 |
| 55 | `Guns` | `1187` | L2/L3/L6 | Open | Gun | D1 |
| 56 | `Guns` | `Makarov` | L2/L3/L6 | Open | Gun | D1 |
| 57 | `Guns` | `WIN70` | L2/L3/L6 | Open | Gun | D1 |
| 58 | `Guns` | `mp5a2_a` | L2/L3/L6 | Open | Gun | D1 |
| 59 | `Guns` | `mp5a3` | L2/L3/L6 | Open | Gun | D1 |
| 60 | `Guns` | `mp5a3_a` | L2/L3/L6 | Open | Gun | D1 |
| 61 | `Guns` | `mp5sda2_a` | L2/L3/L6 | Open | Gun | D1 |
| 62 | `Guns` | `mp5sda3` | L2/L3/L6 | Open | Gun | D1 |
| 63 | `Guns` | `mp5sda3_a` | L2/L3/L6 | Open | Gun | D1 |
| 64 | `Guns` | `ump45` | L2/L3/L6 | Open | Gun | D1 |
| 65 | `Guns` | `ump45_a` | L2/L3/L6 | Open | Gun | D1 |
| 66 | `Guns` | `m4_s` | L2/L3/L6 | Open | Gun | D1 |
| 67 | `Guns` | `m4_c` | L2/L3/L6 | Open | Gun | D1 |
| 68 | `Guns` | `m4_sc` | L2/L3/L6 | Open | Gun | D1 |
| 69 | `Guns` | `m4_a` | L2/L3/L6 | Open | Gun | D1 |
| 70 | `Guns` | `m4_as` | L2/L3/L6 | Open | Gun | D1 |
| 71 | `Guns` | `m4_ac` | L2/L3/L6 | Open | Gun | D1 |
| 72 | `Guns` | `m4_asc` | L2/L3/L6 | Open | Gun | D1 |
| 73 | `Guns` | `m4_r` | L2/L3/L6 | Open | Gun | D1 |
| 74 | `Guns` | `m4_rs` | L2/L3/L6 | Open | Gun | D1 |
| 75 | `Guns` | `m4_rc` | L2/L3/L6 | Open | Gun | D1 |
| 76 | `Guns` | `m4_rsc` | L2/L3/L6 | Open | Gun | D1 |
| 77 | `Guns` | `m4_apt` | L2/L3/L6 | Open | Gun | D1 |
| 78 | `Guns` | `m4_apts` | L2/L3/L6 | Open | Gun | D1 |
| 79 | `Guns` | `m4_aptc` | L2/L3/L6 | Open | Gun | D1 |
| 80 | `Guns` | `m4_aptsc` | L2/L3/L6 | Open | Gun | D1 |
| 81 | `Guns` | `g36_r3` | L2/L3/L6 | Open | Gun | D1 |
| 82 | `Guns` | `g36_r3c` | L2/L3/L6 | Open | Gun | D1 |
| 83 | `Guns` | `m1a_w` | L2/L3/L6 | Open | Gun | D1 |
| 84 | `Guns` | `m1a_s` | L2/L3/L6 | Open | Gun | D1 |
| 85 | `Guns` | `m1a_f` | L2/L3/L6 | Open | Gun | D1 |
| 86 | `Guns` | `mk23_s` | L2/L3/L6 | Open | Gun | D1 |

### ammodefs.dat

| Line | Block | Record | Phase | Status | Test | PAR |
|---:|---|---|---|---|---|---|
| 16 | `AmmoDefs` | `9mmHP` | L2/L3/L6 | Open | Ammo | D2 |
| 17 | `AmmoDefs` | `9mmFMJ` | L2/L3/L6 | Open | Ammo | D2 |
| 18 | `AmmoDefs` | `45HP` | L2/L3/L6 | Open | Ammo | D2 |
| 19 | `AmmoDefs` | `45FMJ` | L2/L3/L6 | Open | Ammo | D2 |
| 20 | `AmmoDefs` | `223` | L2/L3/L6 | Open | Ammo | D2 |
| 21 | `AmmoDefs` | `buckshot` | L2/L3/L6 | Open | Ammo | D2 |
| 22 | `AmmoDefs` | `breaching` | L2/L3/L6 | Open | Ammo | D2 |
| 23 | `AmmoDefs` | `LTL` | L2/L3/L6 | Open | Ammo | D2 |
| 24 | `AmmoDefs` | `308HP` | L2/L3/L6 | Open | Ammo | D2 |
| 25 | `AmmoDefs` | `308FMJ` | L2/L3/L6 | Open | Ammo | D2 |
| 26 | `AmmoDefs` | `223FMJ` | L2/L3/L6 | Open | Ammo | D2 |
| 37 | `AmmoVsBody` | `9mmHP` | L2/L3/L6 | Open | Ammo | D2 |
| 38 | `AmmoVsBody` | `9mmFMJ` | L2/L3/L6 | Open | Ammo | D2 |
| 39 | `AmmoVsBody` | `45HP` | L2/L3/L6 | Open | Ammo | D2 |
| 40 | `AmmoVsBody` | `45FMJ` | L2/L3/L6 | Open | Ammo | D2 |
| 41 | `AmmoVsBody` | `223` | L2/L3/L6 | Open | Ammo | D2 |
| 42 | `AmmoVsBody` | `buckshot` | L2/L3/L6 | Open | Ammo | D2 |
| 43 | `AmmoVsBody` | `breaching` | L2/L3/L6 | Open | Ammo | D2 |
| 44 | `AmmoVsBody` | `LTL` | L2/L3/L6 | Open | Ammo | D2 |
| 45 | `AmmoVsBody` | `308HP` | L2/L3/L6 | Open | Ammo | D2 |
| 46 | `AmmoVsBody` | `308FMJ` | L2/L3/L6 | Open | Ammo | D2 |
| 47 | `AmmoVsBody` | `223FMJ` | L2/L3/L6 | Open | Ammo | D2 |
| 59 | `AmmoVsMaterials` | `9mmHP` | L2/L3/L6 | Open | Ammo | D2 |
| 60 | `AmmoVsMaterials` | `9mmFMJ` | L2/L3/L6 | Open | Ammo | D2 |
| 61 | `AmmoVsMaterials` | `45HP` | L2/L3/L6 | Open | Ammo | D2 |
| 62 | `AmmoVsMaterials` | `45FMJ` | L2/L3/L6 | Open | Ammo | D2 |
| 63 | `AmmoVsMaterials` | `223` | L2/L3/L6 | Open | Ammo | D2 |
| 64 | `AmmoVsMaterials` | `buckshot` | L2/L3/L6 | Open | Ammo | D2 |
| 65 | `AmmoVsMaterials` | `breaching` | L2/L3/L6 | Open | Ammo | D2 |
| 66 | `AmmoVsMaterials` | `LTL` | L2/L3/L6 | Open | Ammo | D2 |
| 67 | `AmmoVsMaterials` | `308HP` | L2/L3/L6 | Open | Ammo | D2 |
| 68 | `AmmoVsMaterials` | `308FMJ` | L2/L3/L6 | Open | Ammo | D2 |
| 69 | `AmmoVsMaterials` | `223FMJ` | L2/L3/L6 | Open | Ammo | D2 |

### Items.dat

| Line | Block | Record | Phase | Status | Test | PAR |
|---:|---|---|---|---|---|---|
| 15 | `Items` | `None` | L3/L6 | Open | Item | D3 |
| 16 | `Items` | `Semtex` | L3/L6 | Open | Item | D3 |
| 17 | `Items` | `Toolkit` | L3/L6 | Open | Item | D3 |
| 18 | `Items` | `Flashbang` | L3/L6 | Open | Item | D3 |
| 19 | `Items` | `M4` | L3/L6 | Open | Item | D3 |
| 20 | `Items` | `MP5` | L3/L6 | Open | Item | D3 |
| 21 | `Items` | `MP5S` | L3/L6 | Open | Item | D3 |
| 22 | `Items` | `1911` | L3/L6 | Open | Item | D3 |
| 23 | `Items` | `Benelli` | L3/L6 | Open | Item | D3 |
| 24 | `Items` | `Chemlite` | L3/L6 | Open | Item | D3 |
| 25 | `Items` | `CSGas` | L3/L6 | Open | Item | D3 |
| 26 | `Items` | `OptiWand` | L3/L6 | Open | Item | D3 |
| 27 | `Items` | `Handcuffs` | L3/L6 | Open | Item | D3 |
| 28 | `Items` | `RIFL_M1A` | L3/L6 | Open | Item | D3 |
| 29 | `Items` | `m4_s` | L3/L6 | Open | Item | D3 |
| 30 | `Items` | `m4_c` | L3/L6 | Open | Item | D3 |
| 31 | `Items` | `m4_sc` | L3/L6 | Open | Item | D3 |
| 32 | `Items` | `m4_a` | L3/L6 | Open | Item | D3 |
| 33 | `Items` | `m4_as` | L3/L6 | Open | Item | D3 |
| 34 | `Items` | `m4_ac` | L3/L6 | Open | Item | D3 |
| 35 | `Items` | `m4_asc` | L3/L6 | Open | Item | D3 |
| 36 | `Items` | `m4_r` | L3/L6 | Open | Item | D3 |
| 37 | `Items` | `m4_rs` | L3/L6 | Open | Item | D3 |
| 38 | `Items` | `m4_rc` | L3/L6 | Open | Item | D3 |
| 39 | `Items` | `m4_rsc` | L3/L6 | Open | Item | D3 |
| 40 | `Items` | `m4_apt` | L3/L6 | Open | Item | D3 |
| 41 | `Items` | `m4_apts` | L3/L6 | Open | Item | D3 |
| 42 | `Items` | `m4_aptc` | L3/L6 | Open | Item | D3 |
| 43 | `Items` | `m4_aptsc` | L3/L6 | Open | Item | D3 |
| 44 | `Items` | `g36_r3` | L3/L6 | Open | Item | D3 |
| 45 | `Items` | `g36_r3c` | L3/L6 | Open | Item | D3 |
| 46 | `Items` | `m1a_w` | L3/L6 | Open | Item | D3 |
| 47 | `Items` | `m1a_s` | L3/L6 | Open | Item | D3 |
| 48 | `Items` | `m1a_f` | L3/L6 | Open | Item | D3 |
| 49 | `Items` | `mp5a2_a` | L3/L6 | Open | Item | D3 |
| 50 | `Items` | `mp5a3` | L3/L6 | Open | Item | D3 |
| 51 | `Items` | `mp5a3_a` | L3/L6 | Open | Item | D3 |
| 52 | `Items` | `mp5sda2_a` | L3/L6 | Open | Item | D3 |
| 53 | `Items` | `mp5sda3` | L3/L6 | Open | Item | D3 |
| 54 | `Items` | `mp5sda3_a` | L3/L6 | Open | Item | D3 |
| 55 | `Items` | `ump45` | L3/L6 | Open | Item | D3 |
| 56 | `Items` | `ump45_a` | L3/L6 | Open | Item | D3 |
| 57 | `Items` | `mk23_s` | L3/L6 | Open | Item | D3 |

### characters.dat

| Line | Block | Record | Phase | Status | Test | PAR |
|---:|---|---|---|---|---|---|
| 22 | `Characters` | `Default` | L3/L6 | Open | Character | H3/D10 |
| 23 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 24 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 25 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 26 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 27 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 28 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 29 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 30 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 31 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 32 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 33 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 34 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 35 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 36 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 37 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 38 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 39 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 40 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 41 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 42 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 43 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 44 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 45 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 46 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 47 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 48 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 49 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 50 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 51 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 52 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 53 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 54 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 55 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 56 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 57 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 58 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 59 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 60 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 61 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 62 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 63 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 64 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 65 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 66 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 67 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 68 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 69 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 70 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 71 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 72 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 73 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 74 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 75 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 76 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 77 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 78 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 79 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 80 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 81 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 82 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 83 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 84 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 85 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 86 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 87 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 88 | `Characters` | `Officer slot` | L3/L6 | Open | Character | H3/D10 |
| 89 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 90 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 91 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 92 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 93 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 94 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 95 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 96 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 97 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 98 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 99 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 100 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 101 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 102 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 103 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 104 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 105 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 106 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 107 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 108 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 109 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 110 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 111 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 112 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 113 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 114 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 115 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 116 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 117 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 118 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 119 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 120 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 121 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 122 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 123 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 124 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 125 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 126 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 127 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 128 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 129 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 130 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 131 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 132 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 133 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 134 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 135 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 136 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 137 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 138 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 139 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 140 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 141 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 142 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 143 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 144 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 145 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 146 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 147 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 148 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 149 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 150 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 151 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 152 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 153 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 154 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 155 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 156 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 157 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 158 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 159 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 160 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 161 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 162 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 163 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 164 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 165 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 166 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 167 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 168 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 169 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 170 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 171 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 172 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 173 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 174 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 175 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 176 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 177 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 178 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 179 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 180 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 181 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 182 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 183 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 184 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 185 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 186 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 187 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 188 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 189 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 190 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 191 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 192 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 193 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 194 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 195 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 196 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 197 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 198 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 199 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 200 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 201 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 202 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 203 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 204 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 205 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 206 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 207 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 208 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 209 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 210 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 211 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 212 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 213 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 214 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 215 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 216 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 217 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 218 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 219 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 220 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 221 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 222 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 223 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 224 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 225 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 226 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 227 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 228 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 229 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 230 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 231 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 232 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 233 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 234 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 235 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 236 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 237 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 238 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 239 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 240 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 241 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 242 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 243 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 244 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 245 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 246 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 247 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 248 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 249 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 250 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 251 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 252 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 253 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 254 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 255 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 256 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 257 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 258 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 259 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 260 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 261 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 262 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 263 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 264 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 265 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 266 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 267 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 268 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 269 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 270 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 271 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 272 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 273 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 274 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 275 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 276 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 277 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 278 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 279 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 280 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 281 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 282 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 283 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 284 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 285 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 286 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 287 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 288 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 289 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 290 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 291 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 292 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 293 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 294 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 295 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 296 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 297 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 298 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 299 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 300 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 301 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 302 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 303 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 304 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 305 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 306 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 307 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 308 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 309 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 310 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 311 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 312 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 313 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 314 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 315 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 316 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 317 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 318 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 319 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 320 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 321 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 322 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 323 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 324 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 325 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 326 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 327 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 328 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 329 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 330 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 331 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 332 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 333 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 334 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 335 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 336 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 337 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 338 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 339 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 340 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 341 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 342 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 343 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 344 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 345 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 346 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 347 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 348 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 349 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 350 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 351 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 352 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 353 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 354 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 355 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 356 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 357 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 358 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 359 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 360 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 361 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 362 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 363 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 364 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 365 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 366 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 367 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 368 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 369 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 370 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 371 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 372 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 373 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 374 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 375 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 376 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 377 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 378 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 379 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 380 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |
| 381 | `Characters` | `Named character` | L3/L6 | Open | Character | H3/D10 |

### maps.dat

| Line | Block | Record | Phase | Status | Test | PAR |
|---:|---|---|---|---|---|---|
| 25 | `MapLoadData` | `default`, entry 0, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 29 | `MapLoadData` | `MissionA`, entry 0, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 38 | `MapLoadData` | `MissionB`, entry 0, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 44 | `MapLoadData` | `MissionB`, entry 1, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 54 | `MapLoadData` | `MissionL`, entry 0, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 65 | `MapLoadData` | `MissionD`, entry 0, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 71 | `MapLoadData` | `MissionD`, entry 1, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 81 | `MapLoadData` | `MissionN`, entry 0, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 90 | `MapLoadData` | `MissionG`, entry 0, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 96 | `MapLoadData` | `MissionG`, entry 1, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 107 | `MapLoadData` | `MissionC`, entry 0, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 117 | `MapLoadData` | `MissionI`, entry 0, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 123 | `MapLoadData` | `MissionI`, entry 1, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 133 | `MapLoadData` | `MissionM`, entry 0, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 139 | `MapLoadData` | `MissionM`, entry 1, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 149 | `MapLoadData` | `MissionX`, entry 0, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 155 | `MapLoadData` | `MissionX`, entry 1, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 165 | `MapLoadData` | `MissionP`, entry 0, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 171 | `MapLoadData` | `MissionP`, entry 1, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 181 | `MapLoadData` | `MissionF`, entry 0, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 190 | `MapLoadData` | `MissionO`, entry 0, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 199 | `MapLoadData` | `MissionS`, entry 0, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 210 | `MapLoadData` | `MissionR`, entry 0, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 216 | `MapLoadData` | `MissionR`, entry 1, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 226 | `MapLoadData` | `MissionY`, entry 0, training 0 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 237 | `MapLoadData` | `MissionW`, entry 0, training 1 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 244 | `MapLoadData` | `MissionW`, entry 1, training 1 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 251 | `MapLoadData` | `MissionW`, entry 2, training 1 | L3/L6 | Partial | Map entry | R6, H3/D10, D20 |
| 291 | `Maps` | `MissionA` | L3/L6 | Open | Career | D8 |
| 292 | `Maps` | `MissionB` | L3/L6 | Open | Career | D8 |
| 293 | `Maps` | `MissionL` | L3/L6 | Open | Career | D8 |
| 294 | `Maps` | `MissionD` | L3/L6 | Open | Career | D8 |
| 295 | `Maps` | `MissionN` | L3/L6 | Open | Career | D8 |
| 296 | `Maps` | `MissionG` | L3/L6 | Open | Career | D8 |
| 297 | `Maps` | `MissionC` | L3/L6 | Open | Career | D8 |
| 298 | `Maps` | `MissionI` | L3/L6 | Open | Career | D8 |
| 299 | `Maps` | `MissionM` | L3/L6 | Open | Career | D8 |
| 300 | `Maps` | `MissionX` | L3/L6 | Open | Career | D8 |
| 301 | `Maps` | `MissionP` | L3/L6 | Open | Career | D8 |
| 302 | `Maps` | `MissionF` | L3/L6 | Open | Career | D8 |
| 303 | `Maps` | `MissionO` | L3/L6 | Open | Career | D8 |
| 304 | `Maps` | `MissionS` | L3/L6 | Open | Career | D8 |
| 305 | `Maps` | `MissionR` | L3/L6 | Open | Career | D8 |
| 306 | `Maps` | `MissionY` | L3/L6 | Open | Career | D8 |
| 311 | `Maps` | `Defeat` | L3/L6 | Open | Career | D8 |
| 312 | `Maps` | `Victory` | L3/L6 | Open | Career | D8 |
| 317 | `Maps` | `MissionW` | L3/L6 | Open | Career | D8 |

### UIDeathmatch.dat

| Line | Block | Record | Phase | Status | Test | PAR |
|---:|---|---|---|---|---|---|
| 9 | `Buttons` | `gun1` | L5/L6 | Open | HUD | M4b |
| 10 | `Buttons` | `gun2` | L5/L6 | Open | HUD | M4b |
| 11 | `Buttons` | `flashbang` | L5/L6 | Open | HUD | M4b |
| 12 | `Buttons` | `csgas` | L5/L6 | Open | HUD | M4b |
| 13 | `Buttons` | `chemlite` | L5/L6 | Open | HUD | M4b |
| 14 | `Buttons` | `semtex` | L5/L6 | Open | HUD | M4b |
| 15 | `Buttons` | `toolkit` | L5/L6 | Open | HUD | M4b |
| 16 | `Buttons` | `handcuffs` | L5/L6 | Open | HUD | M4b |
| 17 | `Buttons` | `optiwand` | L5/L6 | Open | HUD | M4b |
| 18 | `Buttons` | `ammo1` | L5/L6 | Open | HUD | M4b |
| 19 | `Buttons` | `ammo2` | L5/L6 | Open | HUD | M4b |
| 50 | `Indicators` | `GenericUse` | L5/L6 | Open | HUD | M4b |
| 51 | `Indicators` | `HealthMeter` | L5/L6 | Open | HUD | M4b |
| 52 | `Indicators` | `DeathMeter` | L5/L6 | Open | HUD | M4b |
| 53 | `Indicators` | `FlammableGas` | L5/L6 | Open | HUD | M4b |
| 54 | `Indicators` | `Exit` | L5/L6 | Open | HUD | M4b |
| 55 | `Indicators` | `Mode` | L5/L6 | Open | HUD | M4b |
| 56 | `Indicators` | `Progress` | L5/L6 | Open | HUD | M4b |
| 57 | `Indicators` | `Throw` | L5/L6 | Open | HUD | M4b |
| 58 | `Indicators` | `DialogText` | L5/L6 | Open | HUD | M4b |
| 59 | `Indicators` | `Chat` | L5/L6 | Open | HUD | M4b |
| 60 | `Indicators` | `CommandMenu` | L5/L6 | Open | HUD | M4b |
| 61 | `Indicators` | `InteractTick` | L5/L6 | Open | HUD | M4b |
| 114 | `Menu` | `Menu 0, slot 0, next 0` | L5/L6 | Open | Command | G1, M4b |
| 115 | `Menu` | `Menu 1, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 116 | `Menu` | `Menu 1, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 117 | `Menu` | `Menu 1, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 118 | `Menu` | `Menu 1, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 119 | `Menu` | `Menu 1, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 120 | `Menu` | `Menu 1, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 121 | `Menu` | `Menu 1, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 122 | `Menu` | `Menu 1, slot 2, next 22` | L5/L6 | Open | Command | G1, M4b |

### UIDMLead.dat

| Line | Block | Record | Phase | Status | Test | PAR |
|---:|---|---|---|---|---|---|
| 9 | `Buttons` | `gun1` | L5/L6 | Open | HUD | M4b |
| 10 | `Buttons` | `gun2` | L5/L6 | Open | HUD | M4b |
| 11 | `Buttons` | `flashbang` | L5/L6 | Open | HUD | M4b |
| 12 | `Buttons` | `csgas` | L5/L6 | Open | HUD | M4b |
| 13 | `Buttons` | `chemlite` | L5/L6 | Open | HUD | M4b |
| 14 | `Buttons` | `semtex` | L5/L6 | Open | HUD | M4b |
| 15 | `Buttons` | `toolkit` | L5/L6 | Open | HUD | M4b |
| 16 | `Buttons` | `handcuffs` | L5/L6 | Open | HUD | M4b |
| 17 | `Buttons` | `optiwand` | L5/L6 | Open | HUD | M4b |
| 18 | `Buttons` | `ammo1` | L5/L6 | Open | HUD | M4b |
| 19 | `Buttons` | `ammo2` | L5/L6 | Open | HUD | M4b |
| 50 | `Indicators` | `GenericUse` | L5/L6 | Open | HUD | M4b |
| 51 | `Indicators` | `HealthMeter` | L5/L6 | Open | HUD | M4b |
| 52 | `Indicators` | `DeathMeter` | L5/L6 | Open | HUD | M4b |
| 53 | `Indicators` | `FlammableGas` | L5/L6 | Open | HUD | M4b |
| 54 | `Indicators` | `Mode` | L5/L6 | Open | HUD | M4b |
| 55 | `Indicators` | `Progress` | L5/L6 | Open | HUD | M4b |
| 56 | `Indicators` | `Throw` | L5/L6 | Open | HUD | M4b |
| 57 | `Indicators` | `DialogText` | L5/L6 | Open | HUD | M4b |
| 58 | `Indicators` | `Chat` | L5/L6 | Open | HUD | M4b |
| 59 | `Indicators` | `CommandMenu` | L5/L6 | Open | HUD | M4b |
| 60 | `Indicators` | `InteractTick` | L5/L6 | Open | HUD | M4b |
| 113 | `Menu` | `Menu 0, slot 0, next 0` | L5/L6 | Open | Command | G1, M4b |
| 114 | `Menu` | `Menu 1, slot 1, next 2` | L5/L6 | Open | Command | G1, M4b |
| 115 | `Menu` | `Menu 1, slot 2, next 2` | L5/L6 | Open | Command | G1, M4b |
| 116 | `Menu` | `Menu 1, slot 3, next 2` | L5/L6 | Open | Command | G1, M4b |
| 117 | `Menu` | `Menu 1, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 118 | `Menu` | `Menu 1, slot 5, next 0` | L5/L6 | Open | Command | G1, M4b |
| 119 | `Menu` | `Menu 1, slot 6, next 0` | L5/L6 | Open | Command | G1, M4b |
| 120 | `Menu` | `Menu 1, slot 7, next 0` | L5/L6 | Open | Command | G1, M4b |
| 121 | `Menu` | `Menu 1, slot 7, next 0` | L5/L6 | Open | Command | G1, M4b |
| 122 | `Menu` | `Menu 1, slot 7, next 0` | L5/L6 | Open | Command | G1, M4b |
| 123 | `Menu` | `Menu 1, slot 7, next 0` | L5/L6 | Open | Command | G1, M4b |
| 124 | `Menu` | `Menu 1, slot 7, next 0` | L5/L6 | Open | Command | G1, M4b |
| 125 | `Menu` | `Menu 1, slot 7, next 0` | L5/L6 | Open | Command | G1, M4b |
| 126 | `Menu` | `Menu 1, slot 8, next 0` | L5/L6 | Open | Command | G1, M4b |
| 127 | `Menu` | `Menu 1, slot 9, next 23` | L5/L6 | Open | Command | G1, M4b |
| 128 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 129 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 130 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 131 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 132 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 133 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 134 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 135 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 136 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 137 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 138 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 139 | `Menu` | `Menu 2, slot 2, next 7` | L5/L6 | Open | Command | G1, M4b |
| 140 | `Menu` | `Menu 2, slot 2, next 8` | L5/L6 | Open | Command | G1, M4b |
| 141 | `Menu` | `Menu 2, slot 2, next 10` | L5/L6 | Open | Command | G1, M4b |
| 142 | `Menu` | `Menu 2, slot 2, next 11` | L5/L6 | Open | Command | G1, M4b |
| 143 | `Menu` | `Menu 2, slot 2, next 12` | L5/L6 | Open | Command | G1, M4b |
| 144 | `Menu` | `Menu 2, slot 3, next 6` | L5/L6 | Open | Command | G1, M4b |
| 145 | `Menu` | `Menu 2, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 146 | `Menu` | `Menu 2, slot 5, next 0` | L5/L6 | Open | Command | G1, M4b |
| 147 | `Menu` | `Menu 2, slot 6, next 9` | L5/L6 | Open | Command | G1, M4b |
| 148 | `Menu` | `Menu 2, slot 6, next 3` | L5/L6 | Open | Command | G1, M4b |
| 149 | `Menu` | `Menu 2, slot 7, next 0` | L5/L6 | Open | Command | G1, M4b |
| 150 | `Menu` | `Menu 2, slot 8, next 0` | L5/L6 | Open | Command | G1, M4b |
| 151 | `Menu` | `Menu 2, slot 9, next 13` | L5/L6 | Open | Command | G1, M4b |
| 152 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 153 | `Menu` | `Menu 3, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 154 | `Menu` | `Menu 3, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 155 | `Menu` | `Menu 3, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 156 | `Menu` | `Menu 3, slot 5, next 0` | L5/L6 | Open | Command | G1, M4b |
| 157 | `Menu` | `Menu 5, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 158 | `Menu` | `Menu 5, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 159 | `Menu` | `Menu 5, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 160 | `Menu` | `Menu 5, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 161 | `Menu` | `Menu 5, slot 5, next 0` | L5/L6 | Open | Command | G1, M4b |
| 162 | `Menu` | `Menu 6, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 163 | `Menu` | `Menu 6, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 164 | `Menu` | `Menu 6, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 165 | `Menu` | `Menu 7, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 166 | `Menu` | `Menu 7, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 167 | `Menu` | `Menu 8, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 168 | `Menu` | `Menu 8, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 169 | `Menu` | `Menu 9, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 170 | `Menu` | `Menu 9, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 171 | `Menu` | `Menu 10, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 172 | `Menu` | `Menu 10, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 173 | `Menu` | `Menu 11, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 174 | `Menu` | `Menu 11, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 175 | `Menu` | `Menu 12, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 176 | `Menu` | `Menu 12, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 177 | `Menu` | `Menu 13, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 178 | `Menu` | `Menu 13, slot 2, next 14` | L5/L6 | Open | Command | G1, M4b |
| 179 | `Menu` | `Menu 13, slot 3, next 15` | L5/L6 | Open | Command | G1, M4b |
| 180 | `Menu` | `Menu 13, slot 4, next 16` | L5/L6 | Open | Command | G1, M4b |
| 181 | `Menu` | `Menu 13, slot 5, next 0` | L5/L6 | Open | Command | G1, M4b |
| 182 | `Menu` | `Menu 14, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 183 | `Menu` | `Menu 14, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 184 | `Menu` | `Menu 14, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 185 | `Menu` | `Menu 14, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 186 | `Menu` | `Menu 15, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 187 | `Menu` | `Menu 15, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 188 | `Menu` | `Menu 15, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 189 | `Menu` | `Menu 15, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 190 | `Menu` | `Menu 16, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 191 | `Menu` | `Menu 16, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |

### UIDMOfficer.dat

| Line | Block | Record | Phase | Status | Test | PAR |
|---:|---|---|---|---|---|---|
| 9 | `Buttons` | `gun1` | L5/L6 | Open | HUD | M4b |
| 10 | `Buttons` | `gun2` | L5/L6 | Open | HUD | M4b |
| 11 | `Buttons` | `flashbang` | L5/L6 | Open | HUD | M4b |
| 12 | `Buttons` | `csgas` | L5/L6 | Open | HUD | M4b |
| 13 | `Buttons` | `chemlite` | L5/L6 | Open | HUD | M4b |
| 14 | `Buttons` | `semtex` | L5/L6 | Open | HUD | M4b |
| 15 | `Buttons` | `toolkit` | L5/L6 | Open | HUD | M4b |
| 16 | `Buttons` | `handcuffs` | L5/L6 | Open | HUD | M4b |
| 17 | `Buttons` | `optiwand` | L5/L6 | Open | HUD | M4b |
| 18 | `Buttons` | `ammo1` | L5/L6 | Open | HUD | M4b |
| 19 | `Buttons` | `ammo2` | L5/L6 | Open | HUD | M4b |
| 52 | `Indicators` | `GenericUse` | L5/L6 | Open | HUD | M4b |
| 53 | `Indicators` | `HealthMeter` | L5/L6 | Open | HUD | M4b |
| 54 | `Indicators` | `DeathMeter` | L5/L6 | Open | HUD | M4b |
| 55 | `Indicators` | `FlammableGas` | L5/L6 | Open | HUD | M4b |
| 56 | `Indicators` | `Mode` | L5/L6 | Open | HUD | M4b |
| 57 | `Indicators` | `Progress` | L5/L6 | Open | HUD | M4b |
| 58 | `Indicators` | `Throw` | L5/L6 | Open | HUD | M4b |
| 59 | `Indicators` | `Compass` | L5/L6 | Open | HUD | M4b |
| 60 | `Indicators` | `DialogText` | L5/L6 | Open | HUD | M4b |
| 61 | `Indicators` | `Chat` | L5/L6 | Open | HUD | M4b |
| 62 | `Indicators` | `CommandMenu` | L5/L6 | Open | HUD | M4b |
| 63 | `Indicators` | `TargetObject` | L5/L6 | Open | HUD | M4b |
| 64 | `Indicators` | `TargetCharacter` | L5/L6 | Open | HUD | M4b |
| 65 | `Indicators` | `InteractTick` | L5/L6 | Open | HUD | M4b |
| 119 | `Menu` | `Menu 0, slot 0, next 0` | L5/L6 | Open | Command | G1, M4b |
| 120 | `Menu` | `Menu 1, slot 1, next 2` | L5/L6 | Open | Command | G1, M4b |
| 121 | `Menu` | `Menu 1, slot 2, next 3` | L5/L6 | Open | Command | G1, M4b |
| 122 | `Menu` | `Menu 1, slot 3, next 5` | L5/L6 | Open | Command | G1, M4b |
| 123 | `Menu` | `Menu 1, slot 4, next 4` | L5/L6 | Open | Command | G1, M4b |
| 124 | `Menu` | `Menu 1, slot 5, next 0` | L5/L6 | Open | Command | G1, M4b |
| 125 | `Menu` | `Menu 1, slot 6, next 0` | L5/L6 | Open | Command | G1, M4b |
| 126 | `Menu` | `Menu 1, slot 7, next 0` | L5/L6 | Open | Command | G1, M4b |
| 127 | `Menu` | `Menu 1, slot 7, next 0` | L5/L6 | Open | Command | G1, M4b |
| 128 | `Menu` | `Menu 1, slot 7, next 0` | L5/L6 | Open | Command | G1, M4b |
| 129 | `Menu` | `Menu 1, slot 7, next 0` | L5/L6 | Open | Command | G1, M4b |
| 130 | `Menu` | `Menu 1, slot 7, next 0` | L5/L6 | Open | Command | G1, M4b |
| 131 | `Menu` | `Menu 1, slot 7, next 0` | L5/L6 | Open | Command | G1, M4b |
| 132 | `Menu` | `Menu 1, slot 8, next 0` | L5/L6 | Open | Command | G1, M4b |
| 133 | `Menu` | `Menu 1, slot 9, next 24` | L5/L6 | Open | Command | G1, M4b |
| 134 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 135 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 136 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 137 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 138 | `Menu` | `Menu 2, slot 1, next 6` | L5/L6 | Open | Command | G1, M4b |
| 139 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 140 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 141 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 142 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 143 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 144 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 145 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 146 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 147 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 148 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 149 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 150 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 151 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 152 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 153 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 154 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 155 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 156 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 157 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 158 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 159 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 160 | `Menu` | `Menu 2, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 161 | `Menu` | `Menu 2, slot 2, next 6` | L5/L6 | Open | Command | G1, M4b |
| 162 | `Menu` | `Menu 2, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 163 | `Menu` | `Menu 2, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 164 | `Menu` | `Menu 2, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 165 | `Menu` | `Menu 2, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 166 | `Menu` | `Menu 2, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 167 | `Menu` | `Menu 2, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 168 | `Menu` | `Menu 2, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 169 | `Menu` | `Menu 2, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 170 | `Menu` | `Menu 2, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 171 | `Menu` | `Menu 2, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 172 | `Menu` | `Menu 2, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 173 | `Menu` | `Menu 2, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 174 | `Menu` | `Menu 2, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 175 | `Menu` | `Menu 2, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 176 | `Menu` | `Menu 2, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 177 | `Menu` | `Menu 2, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 178 | `Menu` | `Menu 2, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 179 | `Menu` | `Menu 2, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 180 | `Menu` | `Menu 2, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 181 | `Menu` | `Menu 2, slot 2, next 7` | L5/L6 | Open | Command | G1, M4b |
| 182 | `Menu` | `Menu 2, slot 3, next 6` | L5/L6 | Open | Command | G1, M4b |
| 183 | `Menu` | `Menu 2, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 184 | `Menu` | `Menu 2, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 185 | `Menu` | `Menu 2, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 186 | `Menu` | `Menu 2, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 187 | `Menu` | `Menu 2, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 188 | `Menu` | `Menu 2, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 189 | `Menu` | `Menu 2, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 190 | `Menu` | `Menu 2, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 191 | `Menu` | `Menu 2, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 192 | `Menu` | `Menu 2, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 193 | `Menu` | `Menu 2, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 194 | `Menu` | `Menu 2, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 195 | `Menu` | `Menu 2, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 196 | `Menu` | `Menu 2, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 197 | `Menu` | `Menu 2, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 198 | `Menu` | `Menu 2, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 199 | `Menu` | `Menu 2, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 200 | `Menu` | `Menu 2, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 201 | `Menu` | `Menu 2, slot 3, next 8` | L5/L6 | Open | Command | G1, M4b |
| 202 | `Menu` | `Menu 2, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 203 | `Menu` | `Menu 2, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 204 | `Menu` | `Menu 2, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 205 | `Menu` | `Menu 2, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 206 | `Menu` | `Menu 2, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 207 | `Menu` | `Menu 2, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 208 | `Menu` | `Menu 2, slot 4, next 9` | L5/L6 | Open | Command | G1, M4b |
| 209 | `Menu` | `Menu 2, slot 5, next 0` | L5/L6 | Open | Command | G1, M4b |
| 210 | `Menu` | `Menu 2, slot 5, next 0` | L5/L6 | Open | Command | G1, M4b |
| 211 | `Menu` | `Menu 2, slot 5, next 0` | L5/L6 | Open | Command | G1, M4b |
| 212 | `Menu` | `Menu 2, slot 5, next 0` | L5/L6 | Open | Command | G1, M4b |
| 213 | `Menu` | `Menu 2, slot 5, next 0` | L5/L6 | Open | Command | G1, M4b |
| 214 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 215 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 216 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 217 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 218 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 219 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 220 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 221 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 222 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 223 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 224 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 225 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 226 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 227 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 228 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 229 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 230 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 231 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 232 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 233 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 234 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 235 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 236 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 237 | `Menu` | `Menu 3, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 238 | `Menu` | `Menu 3, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 239 | `Menu` | `Menu 3, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 240 | `Menu` | `Menu 3, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 241 | `Menu` | `Menu 3, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 242 | `Menu` | `Menu 3, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 243 | `Menu` | `Menu 3, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 244 | `Menu` | `Menu 3, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 245 | `Menu` | `Menu 3, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 246 | `Menu` | `Menu 3, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 247 | `Menu` | `Menu 3, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 248 | `Menu` | `Menu 3, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 249 | `Menu` | `Menu 3, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 250 | `Menu` | `Menu 3, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 251 | `Menu` | `Menu 3, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 252 | `Menu` | `Menu 3, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 253 | `Menu` | `Menu 3, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 254 | `Menu` | `Menu 3, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 255 | `Menu` | `Menu 3, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 256 | `Menu` | `Menu 3, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 257 | `Menu` | `Menu 3, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 258 | `Menu` | `Menu 3, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 259 | `Menu` | `Menu 3, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 260 | `Menu` | `Menu 3, slot 2, next 7` | L5/L6 | Open | Command | G1, M4b |
| 261 | `Menu` | `Menu 3, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 262 | `Menu` | `Menu 3, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 263 | `Menu` | `Menu 3, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 264 | `Menu` | `Menu 3, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 265 | `Menu` | `Menu 3, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 266 | `Menu` | `Menu 3, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 267 | `Menu` | `Menu 3, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 268 | `Menu` | `Menu 3, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 269 | `Menu` | `Menu 3, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 270 | `Menu` | `Menu 3, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 271 | `Menu` | `Menu 3, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 272 | `Menu` | `Menu 3, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 273 | `Menu` | `Menu 3, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 274 | `Menu` | `Menu 3, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 275 | `Menu` | `Menu 3, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 276 | `Menu` | `Menu 3, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 277 | `Menu` | `Menu 3, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 278 | `Menu` | `Menu 3, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 279 | `Menu` | `Menu 3, slot 3, next 8` | L5/L6 | Open | Command | G1, M4b |
| 280 | `Menu` | `Menu 3, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 281 | `Menu` | `Menu 3, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 282 | `Menu` | `Menu 3, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 283 | `Menu` | `Menu 3, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 284 | `Menu` | `Menu 3, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 285 | `Menu` | `Menu 3, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 286 | `Menu` | `Menu 3, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 287 | `Menu` | `Menu 3, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 288 | `Menu` | `Menu 3, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 289 | `Menu` | `Menu 3, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 290 | `Menu` | `Menu 3, slot 4, next 9` | L5/L6 | Open | Command | G1, M4b |
| 291 | `Menu` | `Menu 3, slot 5, next 0` | L5/L6 | Open | Command | G1, M4b |
| 292 | `Menu` | `Menu 3, slot 5, next 0` | L5/L6 | Open | Command | G1, M4b |
| 293 | `Menu` | `Menu 3, slot 5, next 0` | L5/L6 | Open | Command | G1, M4b |
| 294 | `Menu` | `Menu 3, slot 5, next 0` | L5/L6 | Open | Command | G1, M4b |
| 295 | `Menu` | `Menu 3, slot 6, next 0` | L5/L6 | Open | Command | G1, M4b |
| 296 | `Menu` | `Menu 3, slot 6, next 0` | L5/L6 | Open | Command | G1, M4b |
| 297 | `Menu` | `Menu 3, slot 6, next 0` | L5/L6 | Open | Command | G1, M4b |
| 298 | `Menu` | `Menu 3, slot 7, next 0` | L5/L6 | Open | Command | G1, M4b |
| 299 | `Menu` | `Menu 3, slot 7, next 0` | L5/L6 | Open | Command | G1, M4b |
| 300 | `Menu` | `Menu 4, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 301 | `Menu` | `Menu 4, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 302 | `Menu` | `Menu 4, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 303 | `Menu` | `Menu 4, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 304 | `Menu` | `Menu 4, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 305 | `Menu` | `Menu 4, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 306 | `Menu` | `Menu 4, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 307 | `Menu` | `Menu 4, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 308 | `Menu` | `Menu 4, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 309 | `Menu` | `Menu 4, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 310 | `Menu` | `Menu 4, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 311 | `Menu` | `Menu 4, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 312 | `Menu` | `Menu 4, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 313 | `Menu` | `Menu 4, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 314 | `Menu` | `Menu 4, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 315 | `Menu` | `Menu 4, slot 5, next 0` | L5/L6 | Open | Command | G1, M4b |
| 316 | `Menu` | `Menu 4, slot 5, next 0` | L5/L6 | Open | Command | G1, M4b |
| 317 | `Menu` | `Menu 4, slot 5, next 0` | L5/L6 | Open | Command | G1, M4b |
| 318 | `Menu` | `Menu 4, slot 5, next 0` | L5/L6 | Open | Command | G1, M4b |
| 319 | `Menu` | `Menu 4, slot 5, next 0` | L5/L6 | Open | Command | G1, M4b |
| 320 | `Menu` | `Menu 5, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 321 | `Menu` | `Menu 5, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 322 | `Menu` | `Menu 5, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 323 | `Menu` | `Menu 6, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 324 | `Menu` | `Menu 6, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 325 | `Menu` | `Menu 7, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 326 | `Menu` | `Menu 7, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 327 | `Menu` | `Menu 7, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 328 | `Menu` | `Menu 7, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 329 | `Menu` | `Menu 8, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 330 | `Menu` | `Menu 8, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |
| 331 | `Menu` | `Menu 8, slot 3, next 0` | L5/L6 | Open | Command | G1, M4b |
| 332 | `Menu` | `Menu 8, slot 4, next 0` | L5/L6 | Open | Command | G1, M4b |
| 333 | `Menu` | `Menu 9, slot 1, next 0` | L5/L6 | Open | Command | G1, M4b |
| 334 | `Menu` | `Menu 9, slot 2, next 0` | L5/L6 | Open | Command | G1, M4b |

### UIOfficer.dat

| Line | Block | Record | Phase | Status | Test | PAR |
|---:|---|---|---|---|---|---|
| 9 | `Buttons` | `gun1` | L2/L3/L6 | Open | HUD | M4b |
| 10 | `Buttons` | `gun2` | L2/L3/L6 | Open | HUD | M4b |
| 11 | `Buttons` | `flashbang` | L2/L3/L6 | Open | HUD | M4b |
| 12 | `Buttons` | `csgas` | L2/L3/L6 | Open | HUD | M4b |
| 13 | `Buttons` | `chemlite` | L2/L3/L6 | Open | HUD | M4b |
| 14 | `Buttons` | `semtex` | L2/L3/L6 | Open | HUD | M4b |
| 15 | `Buttons` | `toolkit` | L2/L3/L6 | Open | HUD | M4b |
| 16 | `Buttons` | `handcuffs` | L2/L3/L6 | Open | HUD | M4b |
| 17 | `Buttons` | `optiwand` | L2/L3/L6 | Open | HUD | M4b |
| 18 | `Buttons` | `ammo1` | L2/L3/L6 | Open | HUD | M4b |
| 19 | `Buttons` | `ammo2` | L2/L3/L6 | Open | HUD | M4b |
| 50 | `Indicators` | `GenericUse` | L2/L3/L6 | Open | HUD | M4b |
| 51 | `Indicators` | `HealthMeter` | L2/L3/L6 | Open | HUD | M4b |
| 52 | `Indicators` | `DeathMeter` | L2/L3/L6 | Open | HUD | M4b |
| 53 | `Indicators` | `FlammableGas` | L2/L3/L6 | Open | HUD | M4b |
| 54 | `Indicators` | `Exit` | L2/L3/L6 | Open | HUD | M4b |
| 55 | `Indicators` | `Mode` | L2/L3/L6 | Open | HUD | M4b |
| 56 | `Indicators` | `Progress` | L2/L3/L6 | Open | HUD | M4b |
| 57 | `Indicators` | `Throw` | L2/L3/L6 | Open | HUD | M4b |
| 58 | `Indicators` | `Compass` | L2/L3/L6 | Open | HUD | M4b |
| 59 | `Indicators` | `DialogText` | L2/L3/L6 | Open | HUD | M4b |
| 60 | `Indicators` | `Chat` | L2/L3/L6 | Open | HUD | M4b |
| 61 | `Indicators` | `CommandMenu` | L2/L3/L6 | Open | HUD | M4b |
| 62 | `Indicators` | `TargetObject` | L2/L3/L6 | Open | HUD | M4b |
| 63 | `Indicators` | `TargetCharacter` | L2/L3/L6 | Open | HUD | M4b |
| 64 | `Indicators` | `InteractTick` | L2/L3/L6 | Open | HUD | M4b |
| 118 | `Menu` | `Menu 0, slot 0, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 119 | `Menu` | `Menu 1, slot 1, next 2` | L2/L3/L6 | Open | Command | G1, M4b |
| 120 | `Menu` | `Menu 1, slot 2, next 3` | L2/L3/L6 | Open | Command | G1, M4b |
| 121 | `Menu` | `Menu 1, slot 3, next 5` | L2/L3/L6 | Open | Command | G1, M4b |
| 122 | `Menu` | `Menu 1, slot 4, next 4` | L2/L3/L6 | Open | Command | G1, M4b |
| 123 | `Menu` | `Menu 1, slot 5, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 124 | `Menu` | `Menu 1, slot 6, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 125 | `Menu` | `Menu 1, slot 7, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 126 | `Menu` | `Menu 1, slot 7, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 127 | `Menu` | `Menu 1, slot 7, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 128 | `Menu` | `Menu 1, slot 7, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 129 | `Menu` | `Menu 1, slot 7, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 130 | `Menu` | `Menu 1, slot 7, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 131 | `Menu` | `Menu 1, slot 8, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 132 | `Menu` | `Menu 1, slot 9, next 21` | L2/L3/L6 | Open | Command | G1, M4b |
| 133 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 134 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 135 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 136 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 137 | `Menu` | `Menu 2, slot 1, next 6` | L2/L3/L6 | Open | Command | G1, M4b |
| 138 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 139 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 140 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 141 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 142 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 143 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 144 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 145 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 146 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 147 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 148 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 149 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 150 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 151 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 152 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 153 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 154 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 155 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 156 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 157 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 158 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 159 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 160 | `Menu` | `Menu 2, slot 2, next 6` | L2/L3/L6 | Open | Command | G1, M4b |
| 161 | `Menu` | `Menu 2, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 162 | `Menu` | `Menu 2, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 163 | `Menu` | `Menu 2, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 164 | `Menu` | `Menu 2, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 165 | `Menu` | `Menu 2, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 166 | `Menu` | `Menu 2, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 167 | `Menu` | `Menu 2, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 168 | `Menu` | `Menu 2, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 169 | `Menu` | `Menu 2, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 170 | `Menu` | `Menu 2, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 171 | `Menu` | `Menu 2, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 172 | `Menu` | `Menu 2, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 173 | `Menu` | `Menu 2, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 174 | `Menu` | `Menu 2, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 175 | `Menu` | `Menu 2, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 176 | `Menu` | `Menu 2, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 177 | `Menu` | `Menu 2, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 178 | `Menu` | `Menu 2, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 179 | `Menu` | `Menu 2, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 180 | `Menu` | `Menu 2, slot 2, next 7` | L2/L3/L6 | Open | Command | G1, M4b |
| 181 | `Menu` | `Menu 2, slot 3, next 6` | L2/L3/L6 | Open | Command | G1, M4b |
| 182 | `Menu` | `Menu 2, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 183 | `Menu` | `Menu 2, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 184 | `Menu` | `Menu 2, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 185 | `Menu` | `Menu 2, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 186 | `Menu` | `Menu 2, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 187 | `Menu` | `Menu 2, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 188 | `Menu` | `Menu 2, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 189 | `Menu` | `Menu 2, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 190 | `Menu` | `Menu 2, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 191 | `Menu` | `Menu 2, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 192 | `Menu` | `Menu 2, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 193 | `Menu` | `Menu 2, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 194 | `Menu` | `Menu 2, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 195 | `Menu` | `Menu 2, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 196 | `Menu` | `Menu 2, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 197 | `Menu` | `Menu 2, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 198 | `Menu` | `Menu 2, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 199 | `Menu` | `Menu 2, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 200 | `Menu` | `Menu 2, slot 3, next 8` | L2/L3/L6 | Open | Command | G1, M4b |
| 201 | `Menu` | `Menu 2, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 202 | `Menu` | `Menu 2, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 203 | `Menu` | `Menu 2, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 204 | `Menu` | `Menu 2, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 205 | `Menu` | `Menu 2, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 206 | `Menu` | `Menu 2, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 207 | `Menu` | `Menu 2, slot 4, next 9` | L2/L3/L6 | Open | Command | G1, M4b |
| 208 | `Menu` | `Menu 2, slot 5, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 209 | `Menu` | `Menu 2, slot 5, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 210 | `Menu` | `Menu 2, slot 5, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 211 | `Menu` | `Menu 2, slot 5, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 212 | `Menu` | `Menu 2, slot 5, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 213 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 214 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 215 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 216 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 217 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 218 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 219 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 220 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 221 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 222 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 223 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 224 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 225 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 226 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 227 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 228 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 229 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 230 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 231 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 232 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 233 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 234 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 235 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 236 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 237 | `Menu` | `Menu 3, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 238 | `Menu` | `Menu 3, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 239 | `Menu` | `Menu 3, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 240 | `Menu` | `Menu 3, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 241 | `Menu` | `Menu 3, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 242 | `Menu` | `Menu 3, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 243 | `Menu` | `Menu 3, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 244 | `Menu` | `Menu 3, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 245 | `Menu` | `Menu 3, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 246 | `Menu` | `Menu 3, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 247 | `Menu` | `Menu 3, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 248 | `Menu` | `Menu 3, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 249 | `Menu` | `Menu 3, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 250 | `Menu` | `Menu 3, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 251 | `Menu` | `Menu 3, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 252 | `Menu` | `Menu 3, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 253 | `Menu` | `Menu 3, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 254 | `Menu` | `Menu 3, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 255 | `Menu` | `Menu 3, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 256 | `Menu` | `Menu 3, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 257 | `Menu` | `Menu 3, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 258 | `Menu` | `Menu 3, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 259 | `Menu` | `Menu 3, slot 2, next 7` | L2/L3/L6 | Open | Command | G1, M4b |
| 260 | `Menu` | `Menu 3, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 261 | `Menu` | `Menu 3, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 262 | `Menu` | `Menu 3, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 263 | `Menu` | `Menu 3, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 264 | `Menu` | `Menu 3, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 265 | `Menu` | `Menu 3, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 266 | `Menu` | `Menu 3, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 267 | `Menu` | `Menu 3, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 268 | `Menu` | `Menu 3, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 269 | `Menu` | `Menu 3, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 270 | `Menu` | `Menu 3, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 271 | `Menu` | `Menu 3, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 272 | `Menu` | `Menu 3, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 273 | `Menu` | `Menu 3, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 274 | `Menu` | `Menu 3, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 275 | `Menu` | `Menu 3, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 276 | `Menu` | `Menu 3, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 277 | `Menu` | `Menu 3, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 278 | `Menu` | `Menu 3, slot 3, next 8` | L2/L3/L6 | Open | Command | G1, M4b |
| 279 | `Menu` | `Menu 3, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 280 | `Menu` | `Menu 3, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 281 | `Menu` | `Menu 3, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 282 | `Menu` | `Menu 3, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 283 | `Menu` | `Menu 3, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 284 | `Menu` | `Menu 3, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 285 | `Menu` | `Menu 3, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 286 | `Menu` | `Menu 3, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 287 | `Menu` | `Menu 3, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 288 | `Menu` | `Menu 3, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 289 | `Menu` | `Menu 3, slot 4, next 9` | L2/L3/L6 | Open | Command | G1, M4b |
| 290 | `Menu` | `Menu 3, slot 5, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 291 | `Menu` | `Menu 3, slot 5, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 292 | `Menu` | `Menu 3, slot 5, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 293 | `Menu` | `Menu 3, slot 5, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 294 | `Menu` | `Menu 3, slot 6, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 295 | `Menu` | `Menu 3, slot 6, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 296 | `Menu` | `Menu 3, slot 6, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 297 | `Menu` | `Menu 3, slot 7, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 298 | `Menu` | `Menu 3, slot 7, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 299 | `Menu` | `Menu 4, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 300 | `Menu` | `Menu 4, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 301 | `Menu` | `Menu 4, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 302 | `Menu` | `Menu 4, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 303 | `Menu` | `Menu 4, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 304 | `Menu` | `Menu 4, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 305 | `Menu` | `Menu 4, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 306 | `Menu` | `Menu 4, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 307 | `Menu` | `Menu 4, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 308 | `Menu` | `Menu 4, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 309 | `Menu` | `Menu 4, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 310 | `Menu` | `Menu 4, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 311 | `Menu` | `Menu 4, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 312 | `Menu` | `Menu 4, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 313 | `Menu` | `Menu 4, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 314 | `Menu` | `Menu 4, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 315 | `Menu` | `Menu 4, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 316 | `Menu` | `Menu 4, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 317 | `Menu` | `Menu 4, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 318 | `Menu` | `Menu 4, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 319 | `Menu` | `Menu 4, slot 5, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 320 | `Menu` | `Menu 4, slot 5, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 321 | `Menu` | `Menu 4, slot 5, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 322 | `Menu` | `Menu 4, slot 5, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 323 | `Menu` | `Menu 4, slot 5, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 324 | `Menu` | `Menu 5, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 325 | `Menu` | `Menu 5, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 326 | `Menu` | `Menu 5, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 327 | `Menu` | `Menu 6, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 328 | `Menu` | `Menu 6, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 329 | `Menu` | `Menu 7, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 330 | `Menu` | `Menu 7, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 331 | `Menu` | `Menu 7, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 332 | `Menu` | `Menu 7, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 333 | `Menu` | `Menu 8, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 334 | `Menu` | `Menu 8, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 335 | `Menu` | `Menu 8, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 336 | `Menu` | `Menu 8, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 337 | `Menu` | `Menu 9, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 338 | `Menu` | `Menu 9, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |

### UIOfficerLead.dat

| Line | Block | Record | Phase | Status | Test | PAR |
|---:|---|---|---|---|---|---|
| 9 | `Buttons` | `gun1` | L2/L3/L6 | Open | HUD | M4b |
| 10 | `Buttons` | `gun2` | L2/L3/L6 | Open | HUD | M4b |
| 11 | `Buttons` | `flashbang` | L2/L3/L6 | Open | HUD | M4b |
| 12 | `Buttons` | `csgas` | L2/L3/L6 | Open | HUD | M4b |
| 13 | `Buttons` | `chemlite` | L2/L3/L6 | Open | HUD | M4b |
| 14 | `Buttons` | `semtex` | L2/L3/L6 | Open | HUD | M4b |
| 15 | `Buttons` | `toolkit` | L2/L3/L6 | Open | HUD | M4b |
| 16 | `Buttons` | `handcuffs` | L2/L3/L6 | Open | HUD | M4b |
| 17 | `Buttons` | `optiwand` | L2/L3/L6 | Open | HUD | M4b |
| 18 | `Buttons` | `ammo1` | L2/L3/L6 | Open | HUD | M4b |
| 19 | `Buttons` | `ammo2` | L2/L3/L6 | Open | HUD | M4b |
| 50 | `Indicators` | `GenericUse` | L2/L3/L6 | Open | HUD | M4b |
| 51 | `Indicators` | `HealthMeter` | L2/L3/L6 | Open | HUD | M4b |
| 52 | `Indicators` | `DeathMeter` | L2/L3/L6 | Open | HUD | M4b |
| 53 | `Indicators` | `FlammableGas` | L2/L3/L6 | Open | HUD | M4b |
| 54 | `Indicators` | `Exit` | L2/L3/L6 | Open | HUD | M4b |
| 55 | `Indicators` | `Mode` | L2/L3/L6 | Open | HUD | M4b |
| 56 | `Indicators` | `Progress` | L2/L3/L6 | Open | HUD | M4b |
| 57 | `Indicators` | `Throw` | L2/L3/L6 | Open | HUD | M4b |
| 58 | `Indicators` | `DialogText` | L2/L3/L6 | Open | HUD | M4b |
| 59 | `Indicators` | `Chat` | L2/L3/L6 | Open | HUD | M4b |
| 60 | `Indicators` | `CommandMenu` | L2/L3/L6 | Open | HUD | M4b |
| 61 | `Indicators` | `InteractTick` | L2/L3/L6 | Open | HUD | M4b |
| 114 | `Menu` | `Menu 0, slot 0, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 115 | `Menu` | `Menu 1, slot 1, next 2` | L2/L3/L6 | Open | Command | G1, M4b |
| 116 | `Menu` | `Menu 1, slot 2, next 2` | L2/L3/L6 | Open | Command | G1, M4b |
| 117 | `Menu` | `Menu 1, slot 3, next 2` | L2/L3/L6 | Open | Command | G1, M4b |
| 118 | `Menu` | `Menu 1, slot 4, next 4` | L2/L3/L6 | Open | Command | G1, M4b |
| 119 | `Menu` | `Menu 1, slot 5, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 120 | `Menu` | `Menu 1, slot 6, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 121 | `Menu` | `Menu 1, slot 7, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 122 | `Menu` | `Menu 1, slot 7, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 123 | `Menu` | `Menu 1, slot 7, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 124 | `Menu` | `Menu 1, slot 7, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 125 | `Menu` | `Menu 1, slot 7, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 126 | `Menu` | `Menu 1, slot 7, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 127 | `Menu` | `Menu 1, slot 8, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 128 | `Menu` | `Menu 1, slot 9, next 20` | L2/L3/L6 | Open | Command | G1, M4b |
| 129 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 130 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 131 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 132 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 133 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 134 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 135 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 136 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 137 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 138 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 139 | `Menu` | `Menu 2, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 140 | `Menu` | `Menu 2, slot 2, next 7` | L2/L3/L6 | Open | Command | G1, M4b |
| 141 | `Menu` | `Menu 2, slot 2, next 8` | L2/L3/L6 | Open | Command | G1, M4b |
| 142 | `Menu` | `Menu 2, slot 2, next 10` | L2/L3/L6 | Open | Command | G1, M4b |
| 143 | `Menu` | `Menu 2, slot 2, next 11` | L2/L3/L6 | Open | Command | G1, M4b |
| 144 | `Menu` | `Menu 2, slot 2, next 12` | L2/L3/L6 | Open | Command | G1, M4b |
| 145 | `Menu` | `Menu 2, slot 3, next 6` | L2/L3/L6 | Open | Command | G1, M4b |
| 146 | `Menu` | `Menu 2, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 147 | `Menu` | `Menu 2, slot 5, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 148 | `Menu` | `Menu 2, slot 6, next 9` | L2/L3/L6 | Open | Command | G1, M4b |
| 149 | `Menu` | `Menu 2, slot 6, next 3` | L2/L3/L6 | Open | Command | G1, M4b |
| 150 | `Menu` | `Menu 2, slot 7, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 151 | `Menu` | `Menu 2, slot 8, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 152 | `Menu` | `Menu 2, slot 9, next 13` | L2/L3/L6 | Open | Command | G1, M4b |
| 153 | `Menu` | `Menu 3, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 154 | `Menu` | `Menu 3, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 155 | `Menu` | `Menu 3, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 156 | `Menu` | `Menu 3, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 157 | `Menu` | `Menu 3, slot 5, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 158 | `Menu` | `Menu 4, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 159 | `Menu` | `Menu 4, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 160 | `Menu` | `Menu 4, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 161 | `Menu` | `Menu 4, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 162 | `Menu` | `Menu 4, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 163 | `Menu` | `Menu 4, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 164 | `Menu` | `Menu 4, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 165 | `Menu` | `Menu 4, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 166 | `Menu` | `Menu 4, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 167 | `Menu` | `Menu 4, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 168 | `Menu` | `Menu 4, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 169 | `Menu` | `Menu 4, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 170 | `Menu` | `Menu 4, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 171 | `Menu` | `Menu 4, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 172 | `Menu` | `Menu 4, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 173 | `Menu` | `Menu 4, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 174 | `Menu` | `Menu 4, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 175 | `Menu` | `Menu 4, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 176 | `Menu` | `Menu 4, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 177 | `Menu` | `Menu 4, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 178 | `Menu` | `Menu 4, slot 5, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 179 | `Menu` | `Menu 5, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 180 | `Menu` | `Menu 5, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 181 | `Menu` | `Menu 5, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 182 | `Menu` | `Menu 5, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 183 | `Menu` | `Menu 5, slot 5, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 184 | `Menu` | `Menu 6, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 185 | `Menu` | `Menu 6, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 186 | `Menu` | `Menu 6, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 187 | `Menu` | `Menu 7, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 188 | `Menu` | `Menu 7, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 189 | `Menu` | `Menu 8, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 190 | `Menu` | `Menu 8, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 191 | `Menu` | `Menu 9, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 192 | `Menu` | `Menu 9, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 193 | `Menu` | `Menu 10, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 194 | `Menu` | `Menu 10, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 195 | `Menu` | `Menu 11, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 196 | `Menu` | `Menu 11, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 197 | `Menu` | `Menu 12, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 198 | `Menu` | `Menu 12, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 199 | `Menu` | `Menu 13, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 200 | `Menu` | `Menu 13, slot 2, next 14` | L2/L3/L6 | Open | Command | G1, M4b |
| 201 | `Menu` | `Menu 13, slot 3, next 15` | L2/L3/L6 | Open | Command | G1, M4b |
| 202 | `Menu` | `Menu 13, slot 4, next 16` | L2/L3/L6 | Open | Command | G1, M4b |
| 203 | `Menu` | `Menu 13, slot 5, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 204 | `Menu` | `Menu 14, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 205 | `Menu` | `Menu 14, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 206 | `Menu` | `Menu 14, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 207 | `Menu` | `Menu 14, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 208 | `Menu` | `Menu 15, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 209 | `Menu` | `Menu 15, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 210 | `Menu` | `Menu 15, slot 3, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 211 | `Menu` | `Menu 15, slot 4, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 212 | `Menu` | `Menu 16, slot 1, next 0` | L2/L3/L6 | Open | Command | G1, M4b |
| 213 | `Menu` | `Menu 16, slot 2, next 0` | L2/L3/L6 | Open | Command | G1, M4b |

### mpmodels.dat

| Line | Block | Record | Phase | Status | Test | PAR |
|---:|---|---|---|---|---|---|
| 5 | `MPModels` | `swt_swt3` | L5/L6 | Open | MP model | M3 |
| 6 | `MPModels` | `swt_lgt` | L5/L6 | Open | MP model | M3 |
| 7 | `MPModels` | `swt_mid` | L5/L6 | Open | MP model | M3 |
| 8 | `MPModels` | `swt_hvy` | L5/L6 | Open | MP model | M3 |
| 9 | `MPModels` | `swt_beef` | L5/L6 | Open | MP model | M3 |
| 11 | `MPModels` | `swt_tr1` | L5/L6 | Open | MP model | M3 |
| 12 | `MPModels` | `swt_tr2` | L5/L6 | Open | MP model | M3 |
| 13 | `MPModels` | `swt_tr3` | L5/L6 | Open | MP model | M3 |
| 14 | `MPModels` | `swt_tr4` | L5/L6 | Open | MP model | M3 |
| 15 | `MPModels` | `swt_tr5` | L5/L6 | Open | MP model | M3 |
| 27 | `MPModelArmor` | `swt_swt3` | L5/L6 | Open | MP model | M3 |
| 28 | `MPModelArmor` | `swt_lgt` | L5/L6 | Open | MP model | M3 |
| 29 | `MPModelArmor` | `swt_mid` | L5/L6 | Open | MP model | M3 |
| 30 | `MPModelArmor` | `swt_hvy` | L5/L6 | Open | MP model | M3 |
| 31 | `MPModelArmor` | `swt_beef` | L5/L6 | Open | MP model | M3 |
| 33 | `MPModelArmor` | `swt_tr1` | L5/L6 | Open | MP model | M3 |
| 34 | `MPModelArmor` | `swt_tr2` | L5/L6 | Open | MP model | M3 |
| 35 | `MPModelArmor` | `swt_tr3` | L5/L6 | Open | MP model | M3 |
| 36 | `MPModelArmor` | `swt_tr4` | L5/L6 | Open | MP model | M3 |
| 37 | `MPModelArmor` | `swt_tr5` | L5/L6 | Open | MP model | M3 |

### CustomChat.dat (loose)

| Line | Block | Record | Phase | Status | Test | PAR |
|---:|---|---|---|---|---|---|
| 2 | `CustomChat` | `20/1` | L5/L6 | Open | Chat | M4 |
| 3 | `CustomChat` | `20/2` | L5/L6 | Open | Chat | M4 |
| 4 | `CustomChat` | `20/3` | L5/L6 | Open | Chat | M4 |
| 5 | `CustomChat` | `20/4` | L5/L6 | Open | Chat | M4 |
| 6 | `CustomChat` | `20/5` | L5/L6 | Open | Chat | M4 |
| 7 | `CustomChat` | `20/6` | L5/L6 | Open | Chat | M4 |
| 8 | `CustomChat` | `20/7` | L5/L6 | Open | Chat | M4 |
| 9 | `CustomChat` | `20/8` | L5/L6 | Open | Chat | M4 |
| 10 | `CustomChat` | `20/9` | L5/L6 | Open | Chat | M4 |
| 11 | `CustomChat` | `21/1` | L5/L6 | Open | Chat | M4 |
| 12 | `CustomChat` | `21/2` | L5/L6 | Open | Chat | M4 |
| 13 | `CustomChat` | `21/3` | L5/L6 | Open | Chat | M4 |
| 14 | `CustomChat` | `21/4` | L5/L6 | Open | Chat | M4 |
| 15 | `CustomChat` | `21/5` | L5/L6 | Open | Chat | M4 |
| 16 | `CustomChat` | `21/6` | L5/L6 | Open | Chat | M4 |
| 17 | `CustomChat` | `21/7` | L5/L6 | Open | Chat | M4 |
| 18 | `CustomChat` | `21/8` | L5/L6 | Open | Chat | M4 |
| 19 | `CustomChat` | `21/9` | L5/L6 | Open | Chat | M4 |
| 20 | `CustomChat` | `22/1` | L5/L6 | Open | Chat | M4 |
| 21 | `CustomChat` | `22/2` | L5/L6 | Open | Chat | M4 |
| 22 | `CustomChat` | `22/3` | L5/L6 | Open | Chat | M4 |
| 23 | `CustomChat` | `22/4` | L5/L6 | Open | Chat | M4 |
| 24 | `CustomChat` | `22/5` | L5/L6 | Open | Chat | M4 |
| 25 | `CustomChat` | `22/6` | L5/L6 | Open | Chat | M4 |
| 26 | `CustomChat` | `22/7` | L5/L6 | Open | Chat | M4 |
| 27 | `CustomChat` | `22/8` | L5/L6 | Open | Chat | M4 |
| 28 | `CustomChat` | `22/9` | L5/L6 | Open | Chat | M4 |
| 29 | `CustomChat` | `23/1` | L5/L6 | Open | Chat | M4 |
| 30 | `CustomChat` | `23/2` | L5/L6 | Open | Chat | M4 |
| 31 | `CustomChat` | `23/3` | L5/L6 | Open | Chat | M4 |
| 32 | `CustomChat` | `23/4` | L5/L6 | Open | Chat | M4 |
| 33 | `CustomChat` | `23/5` | L5/L6 | Open | Chat | M4 |
| 34 | `CustomChat` | `23/6` | L5/L6 | Open | Chat | M4 |
| 35 | `CustomChat` | `23/7` | L5/L6 | Open | Chat | M4 |
| 36 | `CustomChat` | `23/8` | L5/L6 | Open | Chat | M4 |
| 37 | `CustomChat` | `23/9` | L5/L6 | Open | Chat | M4 |
| 38 | `CustomChat` | `24/1` | L5/L6 | Open | Chat | M4 |
| 39 | `CustomChat` | `24/2` | L5/L6 | Open | Chat | M4 |
| 40 | `CustomChat` | `24/3` | L5/L6 | Open | Chat | M4 |
| 41 | `CustomChat` | `24/4` | L5/L6 | Open | Chat | M4 |
| 42 | `CustomChat` | `24/5` | L5/L6 | Open | Chat | M4 |
| 43 | `CustomChat` | `24/6` | L5/L6 | Open | Chat | M4 |
| 44 | `CustomChat` | `24/7` | L5/L6 | Open | Chat | M4 |
| 45 | `CustomChat` | `24/8` | L5/L6 | Open | Chat | M4 |
| 46 | `CustomChat` | `24/9` | L5/L6 | Open | Chat | M4 |

## Campaign graph

`Campaigns/SWAT3 Tactical GOTY 10 Man Career.dat` is the only member of the
loose Campaigns directory. Node 0 is the entry, seven nodes refer to playable
scenarios, and the result targets are preserved below. Successful progression
visits 1 → 7055 → 141 → 8625 → 8713 → 5248 → 6226 → WIN. Failure from
each playable node reaches LOSE. The five-man base career is ordered by the
first 16 playable rows of `maps.dat:Maps`, followed by Defeat/Victory.
MissionW follows those endpoints with the training flag set in each of
its three `MapLoadData` entries.

| Source lines | Node | Start / success target | Failure target | Phase | Status | Test | PAR |
|---|---:|---:|---|---|---|---|---|
| 1–4 | 0 | 1 | — | L3/L5/L6 | Open | Career graph | R5b, D8, M1..M4 |
| 5–10 | 1 | 7055 | LOSE | L3/L5/L6 | Open | Career graph | R5b, D8, M1..M4 |
| 11–16 | 141 | 8625 | LOSE | L3/L5/L6 | Open | Career graph | R5b, D8, M1..M4 |
| 17–22 | 5248 | 6226 | LOSE | L3/L5/L6 | Open | Career graph | R5b, D8, M1..M4 |
| 23–28 | 6226 | WIN | LOSE | L3/L5/L6 | Open | Career graph | R5b, D8, M1..M4 |
| 29–34 | 7055 | 141 | LOSE | L3/L5/L6 | Open | Career graph | R5b, D8, M1..M4 |
| 35–40 | 8625 | 8713 | LOSE | L3/L5/L6 | Open | Career graph | R5b, D8, M1..M4 |
| 41–46 | 8713 | 5248 | LOSE | L3/L5/L6 | Open | Career graph | R5b, D8, M1..M4 |

## AVI catalog

All 24 loose AVIs were read by `tools/parity_probe.c`; all video streams
are Indeo 5 (IV50). Eighteen have audio at 22,050 Hz. The 12 Education
filenames join to explicit Movies rows in MENU.DAT case-insensitively.
For the other files the table marks original runtime routing still due
under PAR-R1c. The native port currently has a skip/fallback for
`swat_intro.avi`.

| File | Frame size | Audio | Routing evidence / probe | Phase | Status | Test | PAR |
|---|---|---|---|---|---|---|---|
| `Educ_Movie_Ammo.avi` | 240×180 | PCM16 mono | MENU.DAT line 15027 | L4/L6 | Open | Movie | D19/D22 |
| `Educ_Movie_DeadlyForce.avi` | 240×180 | PCM16 mono | MENU.DAT line 4589 | L4/L6 | Open | Movie | D19/D22 |
| `Educ_Movie_Dynamic.avi` | 240×180 | PCM16 mono | MENU.DAT line 9317 | L4/L6 | Open | Movie | D19/D22 |
| `Educ_Movie_Evac.avi` | 240×180 | PCM16 mono | MENU.DAT line 13221 | L4/L6 | Open | Movie | D19/D22 |
| `Educ_Movie_Flashlight.avi` | 240×180 | PCM16 mono | MENU.DAT line 9002 | L4/L6 | Open | Movie | D19/D22 |
| `Educ_Movie_Force.avi` | 240×180 | PCM16 mono | MENU.DAT line 4457 | L4/L6 | Open | Movie | D19/D22 |
| `Educ_Movie_Lean.avi` | 240×180 | PCM16 mono | MENU.DAT line 11743 | L4/L6 | Open | Movie | D19/D22 |
| `Educ_Movie_Pie.avi` | 240×180 | PCM16 mono | MENU.DAT line 11611 | L4/L6 | Open | Movie | D19/D22 |
| `Educ_Movie_Speedload.avi` | 240×180 | PCM16 mono | MENU.DAT line 14812 | L4/L6 | Open | Movie | D19/D22 |
| `Educ_Movie_Stealth.avi` | 240×180 | PCM16 mono | MENU.DAT line 7005 | L4/L6 | Open | Movie | D19/D22 |
| `Educ_Movie_StealthHall.avi` | 240×180 | PCM16 mono | MENU.DAT line 8076 | L4/L6 | Open | Movie | D19/D22 |
| `Educ_Movie_TactLoad.avi` | 240×180 | PCM16 mono | MENU.DAT line 14664 | L4/L6 | Open | Movie | D19/D22 |
| `Plane.avi` | 640×480 | PCM16 mono | Reference route | L4/L6 | Open | Movie | D19, R1c |
| `PreMovie.avi` | 240×180 | — | Reference route | L4/L6 | Open | Movie | D19, R1c |
| `career_lost.avi` | 640×480 | PCM16 mono | Career entry and return to verify | L4/L6 | Open | Movie | D8, D19, R1c |
| `career_won.avi` | 640×480 | PCM16 mono | Career entry and return to verify | L4/L6 | Open | Movie | D8, D19, R1c |
| `default.avi` | 96×128 | — | Reference route | L4/L6 | Open | Movie | D19, R1c |
| `explosion.avi` | 640×480 | PCM16 mono | Reference route | L4/L6 | Open | Movie | D19, R1c |
| `medal1_crop_final.avi` | 96×128 | — | Career entry and return to verify | L4/L6 | Open | Movie | D8, D19, R1c |
| `medal2_crop_final.avi` | 96×128 | — | Career entry and return to verify | L4/L6 | Open | Movie | D8, D19, R1c |
| `medal3_crop_final.avi` | 96×128 | — | Career entry and return to verify | L4/L6 | Open | Movie | D8, D19, R1c |
| `medal4_crop_final.avi` | 96×128 | — | Career entry and return to verify | L4/L6 | Open | Movie | D8, D19, R1c |
| `sierra.avi` | 640×480 | IMA ADPCM stereo | Boot entry to verify | L4/L6 | Open | Movie | D19, R1c |
| `swat_intro.avi` | 640×480 | PCM16 mono | Port intro fallback; original boot route to verify | L4/L6 | Partial | Movie | D19, R1c |
