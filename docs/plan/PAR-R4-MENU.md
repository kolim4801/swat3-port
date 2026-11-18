# §1.4 appendix A — MENU.DAT block inventory

[Feature inventory and test definitions](MASTER-PLAN.md#14-feature-inventory-parity-source-of-truth) · [Data and media index](PAR-R4-DATA.md)

The [MENU.DAT format notes](../formats/shell-menu-dat.md) describe the reader
and the corpus test for this index.

Source: `SWATDATA/Data/Global/MENU.DAT` in the SHA-256-verified GOG GOTY
`Swatdata.res`. Lines are 1-based in the original CRLF file. The lines column
starts at the declaration and ends with its closing brace. Parent identifies
the declaring line of the enclosing block. Direct records counts
non-comment payload lines inside that block, excluding child declarations
and their contents.

| Depth | Kind | Block occurrences | Phase | Status | Test | PAR |
|---:|---|---:|---|---|---|---|
| 1 | Root | 1 | L1 | Indexed | Tree | R4 |
| 2 | Top-level groups | 24 | L1 | Indexed | Tree | R4 |
| 3 | Screen and variant declarations | 714 | L1 | Indexed | Tree | R4 |
| 4 | Control groups and nested variants | 2,376 | L1 | Indexed | Tree | R4 |
| 5 | Controls inside nested variants | 8 | L1 | Indexed | Tree | R4 |

The source has 3,123 blocks and 723 distinct case-sensitive block labels.
The earlier count of 736 unique names could not be reproduced against this
archive. Reused names are indexed at each occurrence. Screen declarations
include overlays, tabs and detail variants. Their reachability and original
transitions are PAR-R1c acceptance checks. The status in the block tables
tracks runtime data binding. The original WON debrief and Internet entry
points remain locator evidence for the shared/local behavior and D-005 scope.

## Blocks in source order

### `MenuInfo`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 1–32010 | — | `MenuInfo` | 0 | L3/L6 | Open | Shell | D16/H7 |

### `MainMenu`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 8–94 | 1 | `MainMenu` | 0 | L3/L6 | Open | Shell | D16/H7 |
| 10–28 | 8 | `Main_Main` | 0 | L3/L6 | Open | Shell | D16/H7 |
| 12–15 | 10 | `Background` | 1 | L3/L6 | Open | Shell | D16/H7 |
| 17–27 | 10 | `Buttons` | 5 | L3/L6 | Open | Shell | D16/H7 |
| 29–49 | 8 | `Main_Mission` | 0 | L3/L6 | Open | Shell | D16/H7 |
| 31–34 | 29 | `Background` | 1 | L3/L6 | Open | Shell | D16/H7 |
| 36–48 | 29 | `Buttons` | 7 | L3/L6 | Open | Shell | D16/H7 |
| 50–70 | 8 | `Main_Career` | 0 | L3/L6 | Open | Shell | D16/H7 |
| 52–55 | 50 | `Background` | 1 | L3/L6 | Open | Shell | D16/H7 |
| 57–69 | 50 | `Buttons` | 7 | L3/L6 | Open | Shell | D16/H7 |
| 71–92 | 8 | `Main_Multi` | 0 | L5/L6 | Open | MP shell | M1..M4 |
| 73–76 | 71 | `Background` | 1 | L5/L6 | Open | MP shell | M1..M4 |
| 78–91 | 71 | `Buttons` | 8 | L5/L6 | Open | MP shell | M1..M4 |

### `Mission`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 102–2266 | 1 | `Mission` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 104–175 | 102 | `Mission_Main` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 106–109 | 104 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 111–164 | 104 | `Buttons` | 41 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 166–174 | 104 | `TextBoxes` | 4 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 177–197 | 102 | `ElementHi` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 179–182 | 177 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 184–189 | 177 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 191–196 | 177 | `Sprites` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 199–219 | 102 | `GearHi` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 201–204 | 199 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 206–211 | 199 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 213–218 | 199 | `Sprites` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 221–241 | 102 | `ActiveHi` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 223–226 | 221 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 228–233 | 221 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 235–240 | 221 | `Sprites` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 243–280 | 102 | `InfoAa` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 245–248 | 243 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 250–256 | 243 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 258–263 | 243 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 265–270 | 243 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 272–279 | 243 | `Buttons` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 282–322 | 102 | `AdvantageMenuAm` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 284–297 | 282 | `Buttons` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 299–304 | 282 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 306–312 | 282 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 314–321 | 282 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 324–361 | 102 | `InfoBa` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 326–329 | 324 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 331–336 | 324 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 338–344 | 324 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 346–351 | 324 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 353–360 | 324 | `Buttons` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 363–403 | 102 | `AdvantageMenuBm` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 365–378 | 363 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 380–385 | 363 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 387–393 | 363 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 395–402 | 363 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 405–442 | 102 | `InfoCa` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 407–410 | 405 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 412–417 | 405 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 419–425 | 405 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 427–432 | 405 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 434–441 | 405 | `Buttons` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 444–484 | 102 | `AdvantageMenuCm` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 446–459 | 444 | `Buttons` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 461–466 | 444 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 468–474 | 444 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 476–483 | 444 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 486–523 | 102 | `InfoDa` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 488–491 | 486 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 493–498 | 486 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 500–506 | 486 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 508–513 | 486 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 515–522 | 486 | `Buttons` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 525–565 | 102 | `AdvantageMenuDm` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 527–540 | 525 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 542–547 | 525 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 549–555 | 525 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 557–564 | 525 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 567–604 | 102 | `InfoFa` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 569–572 | 567 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 574–579 | 567 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 581–586 | 567 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 588–594 | 567 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 596–603 | 567 | `Buttons` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 606–646 | 102 | `AdvantageMenuFm` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 608–621 | 606 | `Buttons` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 623–628 | 606 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 630–636 | 606 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 638–645 | 606 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 648–685 | 102 | `InfoGa` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 650–653 | 648 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 655–660 | 648 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 662–667 | 648 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 669–675 | 648 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 677–684 | 648 | `Buttons` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 687–727 | 102 | `AdvantageMenuGm` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 689–702 | 687 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 704–709 | 687 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 711–717 | 687 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 719–726 | 687 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 729–766 | 102 | `InfoIa` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 731–734 | 729 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 736–741 | 729 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 743–748 | 729 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 750–756 | 729 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 758–765 | 729 | `Buttons` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 768–808 | 102 | `AdvantageMenuIm` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 770–783 | 768 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 785–790 | 768 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 792–798 | 768 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 800–807 | 768 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 810–847 | 102 | `InfoLa` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 812–815 | 810 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 817–822 | 810 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 824–829 | 810 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 831–837 | 810 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 839–846 | 810 | `Buttons` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 849–889 | 102 | `AdvantageMenuLm` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 851–864 | 849 | `Buttons` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 866–871 | 849 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 873–879 | 849 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 881–888 | 849 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 891–928 | 102 | `InfoMa` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 893–896 | 891 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 898–903 | 891 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 905–910 | 891 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 912–918 | 891 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 920–927 | 891 | `Buttons` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 930–970 | 102 | `AdvantageMenuMm` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 932–945 | 930 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 947–952 | 930 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 954–960 | 930 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 962–969 | 930 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 972–1009 | 102 | `InfoNa` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 974–977 | 972 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 979–984 | 972 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 986–991 | 972 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 993–999 | 972 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1001–1008 | 972 | `Buttons` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1011–1051 | 102 | `AdvantageMenuNm` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1013–1026 | 1011 | `Buttons` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1028–1033 | 1011 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1035–1041 | 1011 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1043–1050 | 1011 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1053–1090 | 102 | `InfoOa` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1055–1058 | 1053 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1060–1065 | 1053 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1067–1072 | 1053 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1074–1080 | 1053 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1082–1089 | 1053 | `Buttons` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1092–1132 | 102 | `AdvantageMenuOm` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1094–1107 | 1092 | `Buttons` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1109–1114 | 1092 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1116–1122 | 1092 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1124–1131 | 1092 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1134–1171 | 102 | `InfoPa` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1136–1139 | 1134 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1141–1146 | 1134 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1148–1153 | 1134 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1155–1161 | 1134 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1163–1170 | 1134 | `Buttons` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1173–1213 | 102 | `AdvantageMenuPm` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1175–1188 | 1173 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1190–1195 | 1173 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1197–1203 | 1173 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1205–1212 | 1173 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1215–1252 | 102 | `InfoRa` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1217–1220 | 1215 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1222–1227 | 1215 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1229–1234 | 1215 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1236–1242 | 1215 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1244–1251 | 1215 | `Buttons` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1254–1294 | 102 | `AdvantageMenuRm` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1256–1269 | 1254 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1271–1276 | 1254 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1278–1284 | 1254 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1286–1293 | 1254 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1296–1333 | 102 | `InfoSa` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1298–1301 | 1296 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1303–1308 | 1296 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1310–1315 | 1296 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1317–1323 | 1296 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1325–1332 | 1296 | `Buttons` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1335–1375 | 102 | `AdvantageMenuSm` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1337–1350 | 1335 | `Buttons` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1352–1357 | 1335 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1359–1365 | 1335 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1367–1374 | 1335 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1377–1414 | 102 | `InfoXa` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1379–1382 | 1377 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1384–1389 | 1377 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1391–1396 | 1377 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1398–1404 | 1377 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1406–1413 | 1377 | `Buttons` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1416–1456 | 102 | `AdvantageMenuXm` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1418–1431 | 1416 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1433–1438 | 1416 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1440–1446 | 1416 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1448–1455 | 1416 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1458–1495 | 102 | `InfoYa` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1460–1463 | 1458 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1465–1470 | 1458 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1472–1477 | 1458 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1479–1485 | 1458 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1487–1494 | 1458 | `Buttons` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1497–1537 | 102 | `AdvantageMenuYm` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1499–1512 | 1497 | `Buttons` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1514–1519 | 1497 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1521–1527 | 1497 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1529–1536 | 1497 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1539–1576 | 102 | `InfoWa` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1541–1544 | 1539 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1546–1551 | 1539 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1553–1558 | 1539 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1560–1566 | 1539 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1568–1575 | 1539 | `Buttons` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1578–1617 | 102 | `AdvantageMenuWm` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1580–1592 | 1578 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1594–1599 | 1578 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1601–1607 | 1578 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1609–1616 | 1578 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1621–1642 | 102 | `Short_InfoA` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1623–1626 | 1621 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1628–1631 | 1621 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1633–1636 | 1621 | `Sprites` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1638–1641 | 1621 | `TransparentBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1644–1665 | 102 | `Short_InfoB` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1646–1649 | 1644 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1651–1654 | 1644 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1656–1659 | 1644 | `Sprites` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1661–1664 | 1644 | `TransparentBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1667–1688 | 102 | `Short_InfoC` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1669–1672 | 1667 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1674–1677 | 1667 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1679–1682 | 1667 | `Sprites` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1684–1687 | 1667 | `TransparentBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1690–1711 | 102 | `Short_InfoD` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1692–1695 | 1690 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1697–1700 | 1690 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1702–1705 | 1690 | `Sprites` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1707–1710 | 1690 | `TransparentBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1713–1734 | 102 | `Short_InfoF` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1715–1718 | 1713 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1720–1723 | 1713 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1725–1728 | 1713 | `Sprites` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1730–1733 | 1713 | `TransparentBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1736–1757 | 102 | `Short_InfoG` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1738–1741 | 1736 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1743–1746 | 1736 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1748–1751 | 1736 | `Sprites` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1753–1756 | 1736 | `TransparentBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1759–1780 | 102 | `Short_InfoI` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1761–1764 | 1759 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1766–1769 | 1759 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1771–1774 | 1759 | `Sprites` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1776–1779 | 1759 | `TransparentBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1782–1803 | 102 | `Short_InfoL` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1784–1787 | 1782 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1789–1792 | 1782 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1794–1797 | 1782 | `Sprites` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1799–1802 | 1782 | `TransparentBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1805–1826 | 102 | `Short_InfoM` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1807–1810 | 1805 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1812–1815 | 1805 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1817–1820 | 1805 | `Sprites` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1822–1825 | 1805 | `TransparentBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1828–1849 | 102 | `Short_InfoN` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1830–1833 | 1828 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1835–1838 | 1828 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1840–1843 | 1828 | `Sprites` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1845–1848 | 1828 | `TransparentBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1851–1872 | 102 | `Short_InfoO` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1853–1856 | 1851 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1858–1861 | 1851 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1863–1866 | 1851 | `Sprites` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1868–1871 | 1851 | `TransparentBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1874–1895 | 102 | `Short_InfoP` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1876–1879 | 1874 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1881–1884 | 1874 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1886–1889 | 1874 | `Sprites` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1891–1894 | 1874 | `TransparentBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1897–1918 | 102 | `Short_InfoR` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1899–1902 | 1897 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1904–1907 | 1897 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1909–1912 | 1897 | `Sprites` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1914–1917 | 1897 | `TransparentBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1920–1941 | 102 | `Short_InfoS` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1922–1925 | 1920 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1927–1930 | 1920 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1932–1935 | 1920 | `Sprites` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1937–1940 | 1920 | `TransparentBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1943–1964 | 102 | `Short_InfoW` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1945–1948 | 1943 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1950–1953 | 1943 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1955–1958 | 1943 | `Sprites` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1960–1963 | 1943 | `TransparentBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1966–1987 | 102 | `Short_InfoX` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1968–1971 | 1966 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1973–1976 | 1966 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1978–1981 | 1966 | `Sprites` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1983–1986 | 1966 | `TransparentBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1989–2010 | 102 | `Short_InfoY` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1991–1994 | 1989 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 1996–1999 | 1989 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2001–2004 | 1989 | `Sprites` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2006–2009 | 1989 | `TransparentBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2013–2026 | 102 | `Division1` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2015–2018 | 2013 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2020–2025 | 2013 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2027–2040 | 102 | `Division2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2029–2032 | 2027 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2034–2039 | 2027 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2041–2054 | 102 | `Division3` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2043–2046 | 2041 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2048–2053 | 2041 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2055–2068 | 102 | `Division4` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2057–2060 | 2055 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2062–2067 | 2055 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2069–2082 | 102 | `Division5` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2071–2074 | 2069 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2076–2081 | 2069 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2083–2096 | 102 | `Division6` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2085–2088 | 2083 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2090–2095 | 2083 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2097–2110 | 102 | `Division7` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2099–2102 | 2097 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2104–2109 | 2097 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2111–2124 | 102 | `Division8` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2113–2116 | 2111 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2118–2123 | 2111 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2125–2138 | 102 | `Division9` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2127–2130 | 2125 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2132–2137 | 2125 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2139–2152 | 102 | `Division10` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2141–2144 | 2139 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2146–2151 | 2139 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2153–2166 | 102 | `Division11` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2155–2158 | 2153 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2160–2165 | 2153 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2167–2180 | 102 | `Division12` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2169–2172 | 2167 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2174–2179 | 2167 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2181–2194 | 102 | `Division13` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2183–2186 | 2181 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2188–2193 | 2181 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2195–2208 | 102 | `Division14` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2197–2200 | 2195 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2202–2207 | 2195 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2209–2222 | 102 | `Division15` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2211–2214 | 2209 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2216–2221 | 2209 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2223–2236 | 102 | `Division16` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2225–2228 | 2223 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2230–2235 | 2223 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2237–2250 | 102 | `Division17` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2239–2242 | 2237 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2244–2249 | 2237 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2251–2264 | 102 | `Division18` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2253–2256 | 2251 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 2258–2263 | 2251 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |

### `Element`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 2273–2567 | 1 | `Element` | 0 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2275–2451 | 2273 | `ElementMain` | 0 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2277–2280 | 2275 | `Background` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2282–2313 | 2275 | `VariableSprites` | 27 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2315–2320 | 2275 | `VariableFrameSprites` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2322–2358 | 2275 | `VariableTextBoxes` | 19 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2360–2387 | 2275 | `VariableScrollTextBoxes` | 16 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2390–2404 | 2275 | `TextBoxes` | 9 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2406–2414 | 2275 | `TransparentBoxes` | 0 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2416–2449 | 2275 | `Buttons` | 23 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2453–2473 | 2273 | `MissionHi` | 0 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2455–2458 | 2453 | `Background` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2460–2465 | 2453 | `TextBoxes` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2467–2472 | 2453 | `Sprites` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2475–2495 | 2273 | `GearHi` | 0 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2477–2480 | 2475 | `Background` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2482–2487 | 2475 | `TextBoxes` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2489–2494 | 2475 | `Sprites` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2497–2517 | 2273 | `ActiveHi` | 0 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2499–2502 | 2497 | `Background` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2504–2509 | 2497 | `TextBoxes` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2511–2516 | 2497 | `Sprites` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2519–2532 | 2273 | `BioText` | 0 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2521–2524 | 2519 | `Background` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2526–2531 | 2519 | `VariableScrollTextBoxes` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2534–2566 | 2273 | `MedalDisplay` | 0 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2536–2539 | 2534 | `Background` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2541–2549 | 2534 | `VariableTextBoxes` | 4 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 2551–2564 | 2534 | `VariableFrameSprites` | 8 | L3/L6 | Open | Roster | D16/H7, H2/D7 |

### `Weapon`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 2573–3852 | 1 | `Weapon` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2575–2720 | 2573 | `WeaponMain` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2577–2580 | 2575 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2581–2596 | 2575 | `VariableSprites` | 11 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2598–2607 | 2575 | `VariableFrameSprites` | 5 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2609–2642 | 2575 | `VariableTextBoxes` | 21 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2644–2680 | 2575 | `TextBoxes` | 26 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2683–2690 | 2575 | `TransparentBoxes` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2692–2718 | 2575 | `Buttons` | 16 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2722–2742 | 2573 | `MissionHi` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2724–2727 | 2722 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2729–2734 | 2722 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2736–2741 | 2722 | `Sprites` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2744–2764 | 2573 | `ElementHi` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2746–2749 | 2744 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2751–2756 | 2744 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2758–2763 | 2744 | `Sprites` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2766–2786 | 2573 | `ActiveHi` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2768–2771 | 2766 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2773–2778 | 2766 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2780–2785 | 2766 | `Sprites` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2792–2858 | 2573 | `M4` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2794–2797 | 2792 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2799–2805 | 2792 | `TransparentBoxes` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2807–2813 | 2792 | `VariableTextBoxes` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2815–2825 | 2792 | `Sprites` | 6 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2827–2835 | 2792 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2837–2842 | 2792 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2844–2857 | 2792 | `Buttons` | 8 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2860–2879 | 2573 | `M4PL` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2862–2865 | 2860 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2866–2871 | 2860 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2873–2878 | 2860 | `Sprites` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2881–2900 | 2573 | `M4SL` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2883–2886 | 2881 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2887–2892 | 2881 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2894–2899 | 2881 | `Sprites` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2902–2960 | 2573 | `Benelli` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2904–2907 | 2902 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2909–2915 | 2902 | `VariableTextBoxes` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2917–2927 | 2902 | `Sprites` | 6 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2929–2937 | 2902 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2939–2944 | 2902 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2946–2959 | 2902 | `Buttons` | 8 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2962–2981 | 2573 | `BenPL` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2964–2967 | 2962 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2968–2973 | 2962 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2975–2980 | 2962 | `Sprites` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2983–3002 | 2573 | `BenSL` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2985–2988 | 2983 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2989–2994 | 2983 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 2996–3001 | 2983 | `Sprites` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3004–3062 | 2573 | `MP5` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3006–3009 | 3004 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3011–3017 | 3004 | `VariableTextBoxes` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3019–3029 | 3004 | `Sprites` | 6 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3031–3039 | 3004 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3041–3046 | 3004 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3048–3061 | 3004 | `Buttons` | 8 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3064–3083 | 2573 | `MP-5PL` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3066–3069 | 3064 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3070–3075 | 3064 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3077–3082 | 3064 | `Sprites` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3085–3104 | 2573 | `MP-5SL` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3087–3090 | 3085 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3091–3096 | 3085 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3098–3103 | 3085 | `Sprites` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3106–3164 | 2573 | `MP5S` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3108–3111 | 3106 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3113–3119 | 3106 | `VariableTextBoxes` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3121–3131 | 3106 | `Sprites` | 6 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3133–3141 | 3106 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3143–3148 | 3106 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3150–3163 | 3106 | `Buttons` | 8 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3166–3185 | 2573 | `MP-5SPL` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3168–3171 | 3166 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3172–3177 | 3166 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3179–3184 | 3166 | `Sprites` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3187–3206 | 2573 | `MP-5SSL` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3189–3192 | 3187 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3193–3198 | 3187 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3200–3205 | 3187 | `Sprites` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3211–3269 | 2573 | `1911` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3213–3216 | 3211 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3218–3224 | 3211 | `VariableTextBoxes` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3226–3236 | 3211 | `Sprites` | 6 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3238–3243 | 3211 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3245–3253 | 3211 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3254–3267 | 3211 | `Buttons` | 6 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3271–3290 | 2573 | `1911PL` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3273–3276 | 3271 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3277–3282 | 3271 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3284–3289 | 3271 | `Sprites` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3292–3311 | 2573 | `1911SL` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3294–3297 | 3292 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3298–3303 | 3292 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3305–3310 | 3292 | `Sprites` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3316–3356 | 2573 | `Toolkit` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3318–3321 | 3316 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3323–3330 | 3316 | `Buttons` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3332–3338 | 3316 | `Sprites` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3340–3345 | 3316 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3347–3355 | 3316 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3358–3398 | 2573 | `Handcuffs` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3360–3363 | 3358 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3365–3372 | 3358 | `Buttons` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3374–3380 | 3358 | `Sprites` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3382–3387 | 3358 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3389–3397 | 3358 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3400–3450 | 2573 | `CS` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3402–3405 | 3400 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3407–3416 | 3400 | `Buttons` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3418–3423 | 3400 | `VariableTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3425–3432 | 3400 | `Sprites` | 3 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3434–3439 | 3400 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3441–3449 | 3400 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3452–3502 | 2573 | `C2` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3454–3457 | 3452 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3459–3468 | 3452 | `Buttons` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3470–3475 | 3452 | `VariableTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3477–3484 | 3452 | `Sprites` | 3 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3486–3491 | 3452 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3493–3501 | 3452 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3504–3554 | 2573 | `Flashbang` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3506–3509 | 3504 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3511–3520 | 3504 | `Buttons` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3522–3527 | 3504 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3529–3534 | 3504 | `VariableTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3536–3543 | 3504 | `Sprites` | 3 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3545–3553 | 3504 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3556–3596 | 2573 | `Chemlight` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3558–3561 | 3556 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3563–3570 | 3556 | `Buttons` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3572–3578 | 3556 | `Sprites` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3580–3585 | 3556 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3587–3595 | 3556 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3598–3638 | 2573 | `Optiwand` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3600–3603 | 3598 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3605–3612 | 3598 | `Buttons` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3614–3620 | 3598 | `Sprites` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3622–3627 | 3598 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3629–3637 | 3598 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3642–3682 | 2573 | `Shoes` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3644–3647 | 3642 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3649–3656 | 3642 | `Buttons` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3658–3664 | 3642 | `Sprites` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3666–3671 | 3642 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3673–3681 | 3642 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3684–3724 | 2573 | `Helmet` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3686–3689 | 3684 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3691–3698 | 3684 | `Buttons` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3700–3706 | 3684 | `Sprites` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3708–3713 | 3684 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3715–3723 | 3684 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3726–3766 | 2573 | `Holster` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3728–3731 | 3726 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3733–3740 | 3726 | `Buttons` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3742–3748 | 3726 | `Sprites` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3750–3755 | 3726 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3757–3765 | 3726 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3768–3808 | 2573 | `Vest` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3770–3773 | 3768 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3775–3782 | 3768 | `Buttons` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3784–3790 | 3768 | `Sprites` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3792–3797 | 3768 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3799–3807 | 3768 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3810–3850 | 2573 | `Belacalava` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3812–3815 | 3810 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3817–3824 | 3810 | `Buttons` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3826–3832 | 3810 | `Sprites` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3834–3839 | 3810 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 3841–3849 | 3810 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |

### `Education`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 3857–16865 | 1 | `Education` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 3859–3875 | 3857 | `EducationMain` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 3861–3864 | 3859 | `Background` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 3866–3874 | 3859 | `Buttons` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 3886–3945 | 3857 | `DPlatoonHistoryText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 3888–3893 | 3886 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 3895–3910 | 3886 | `TextBoxes` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 3912–3933 | 3886 | `Buttons` | 6 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 3935–3944 | 3886 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 3946–3997 | 3857 | `DPlatoonHistorySlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 3948–3963 | 3946 | `TextBoxes` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 3964–3985 | 3946 | `Buttons` | 7 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 3986–3996 | 3946 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 3998–4049 | 3857 | `DPlatoonHistorySlide2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4000–4015 | 3998 | `TextBoxes` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4016–4037 | 3998 | `Buttons` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4038–4048 | 3998 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4050–4101 | 3857 | `DPlatoonHistorySlide3` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4052–4067 | 4050 | `TextBoxes` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4068–4089 | 4050 | `Buttons` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4090–4100 | 4050 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4102–4153 | 3857 | `DPlatoonHistorySlide4` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4104–4119 | 4102 | `TextBoxes` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4120–4141 | 4102 | `Buttons` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4142–4152 | 4102 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4154–4205 | 3857 | `DPlatoonHistorySlide5` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4156–4171 | 4154 | `TextBoxes` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4172–4193 | 4154 | `Buttons` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4194–4204 | 4154 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4206–4256 | 3857 | `DPlatoonHistorySlide6` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4208–4223 | 4206 | `TextBoxes` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4224–4244 | 4206 | `Buttons` | 7 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4245–4255 | 4206 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4261–4324 | 3857 | `DPlatoonStructureText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4263–4268 | 4261 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4270–4287 | 4261 | `TextBoxes` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4289–4312 | 4261 | `Buttons` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4314–4323 | 4261 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4325–4382 | 3857 | `DPlatoonStructureSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4327–4344 | 4325 | `TextBoxes` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4346–4369 | 4325 | `Buttons` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4371–4381 | 4325 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4387–4450 | 3857 | `DPlatoonForceText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4389–4394 | 4387 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4396–4413 | 4387 | `TextBoxes` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4415–4438 | 4387 | `Buttons` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4440–4449 | 4387 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4451–4514 | 3857 | `DPlatoonForceMovie` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4453–4458 | 4451 | `Movies` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4460–4477 | 4451 | `TextBoxes` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4479–4502 | 4451 | `Buttons` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4504–4513 | 4451 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4519–4582 | 3857 | `DPlatoonDeadlyForceText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4521–4526 | 4519 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4528–4545 | 4519 | `TextBoxes` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4547–4570 | 4519 | `Buttons` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4572–4581 | 4519 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4583–4646 | 3857 | `DPlatoonDeadlyForceMovie` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4585–4590 | 4583 | `Movies` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4592–4609 | 4583 | `TextBoxes` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4611–4634 | 4583 | `Buttons` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4636–4645 | 4583 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4651–4718 | 3857 | `DPlatoonCommendationsText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4653–4658 | 4651 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4660–4679 | 4651 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4681–4706 | 4651 | `Buttons` | 9 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4708–4717 | 4651 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4723–4790 | 3857 | `DPlatoonMedalOfValorText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4725–4730 | 4723 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4732–4751 | 4723 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4753–4778 | 4723 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4780–4789 | 4723 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4791–4853 | 3857 | `DPlatoonMedalOfValorSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4794–4813 | 4791 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4815–4840 | 4791 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4842–4852 | 4791 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4854–4922 | 3857 | `DPlatoonMedalOfValorDialog` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4857–4876 | 4854 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4878–4903 | 4854 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4905–4914 | 4854 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4916–4921 | 4854 | `VoiceOvers` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4927–4994 | 3857 | `DPlatoonPoliceMedalText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4929–4934 | 4927 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4936–4955 | 4927 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4957–4982 | 4927 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4984–4993 | 4927 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4995–5057 | 3857 | `DPlatoonPoliceMedalSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 4998–5017 | 4995 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5019–5044 | 4995 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5046–5056 | 4995 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5058–5125 | 3857 | `DPlatoonPoliceMedalDialog` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5061–5080 | 5058 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5082–5107 | 5058 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5109–5118 | 5058 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5119–5124 | 5058 | `VoiceOvers` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5130–5197 | 3857 | `DPlatoonPoliceStarText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5132–5137 | 5130 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5139–5158 | 5130 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5160–5185 | 5130 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5187–5196 | 5130 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5198–5260 | 3857 | `DPlatoonPoliceStarSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5201–5220 | 5198 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5222–5247 | 5198 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5249–5259 | 5198 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5261–5328 | 3857 | `DPlatoonPoliceStarDialog` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5264–5283 | 5261 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5285–5310 | 5261 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5312–5321 | 5261 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5322–5327 | 5261 | `VoiceOvers` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5333–5400 | 3857 | `DPlatoonPoliceCommissionText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5335–5340 | 5333 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5342–5361 | 5333 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5363–5388 | 5333 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5390–5399 | 5333 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5401–5463 | 3857 | `DPlatoonPoliceCommissionSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5404–5423 | 5401 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5425–5450 | 5401 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5452–5462 | 5401 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5464–5531 | 3857 | `DPlatoonPoliceCommissionDialog` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5467–5486 | 5464 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5488–5513 | 5464 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5515–5524 | 5464 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5525–5530 | 5464 | `VoiceOvers` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5536–5605 | 3857 | `DPlatoonIncidentText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5538–5543 | 5536 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5545–5565 | 5536 | `TextBoxes` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5567–5593 | 5536 | `Buttons` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5595–5604 | 5536 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5610–5679 | 3857 | `DPlatoonBarricadeText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5612–5617 | 5610 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5619–5639 | 5610 | `TextBoxes` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5641–5667 | 5610 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5669–5678 | 5610 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5680–5743 | 3857 | `DPlatoonBarricadeSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5682–5702 | 5680 | `TextBoxes` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5704–5730 | 5680 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5732–5742 | 5680 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5748–5817 | 3857 | `DPlatoonHostageText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5750–5755 | 5748 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5757–5777 | 5748 | `TextBoxes` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5779–5805 | 5748 | `Buttons` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5807–5816 | 5748 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5818–5881 | 3857 | `DPlatoonHostageSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5820–5840 | 5818 | `TextBoxes` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5842–5868 | 5818 | `Buttons` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5870–5880 | 5818 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5882–5950 | 3857 | `DPlatoonHostageDialog` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5884–5904 | 5882 | `TextBoxes` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5906–5932 | 5882 | `Buttons` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5934–5943 | 5882 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5944–5949 | 5882 | `VoiceOvers` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5955–6024 | 3857 | `DPlatoonHighRiskText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5957–5962 | 5955 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5964–5984 | 5955 | `TextBoxes` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 5986–6012 | 5955 | `Buttons` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6014–6023 | 5955 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6025–6093 | 3857 | `DPlatoonHighRiskDialog` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6027–6047 | 6025 | `TextBoxes` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6049–6075 | 6025 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6077–6086 | 6025 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6087–6092 | 6025 | `VoiceOvers` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6098–6167 | 3857 | `DPlatoonDignitaryText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6100–6105 | 6098 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6107–6127 | 6098 | `TextBoxes` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6129–6155 | 6098 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6157–6166 | 6098 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6168–6231 | 3857 | `DPlatoonDignitarySlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6170–6190 | 6168 | `TextBoxes` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6192–6218 | 6168 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6220–6230 | 6168 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6232–6300 | 3857 | `DPlatoonDignitaryDialog` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6234–6254 | 6232 | `TextBoxes` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6256–6282 | 6232 | `Buttons` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6284–6293 | 6232 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6294–6299 | 6232 | `VoiceOvers` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6305–6374 | 3857 | `DPlatoonRapidDeploymentText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6307–6312 | 6305 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6314–6334 | 6305 | `TextBoxes` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6336–6362 | 6305 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6364–6373 | 6305 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6375–6438 | 3857 | `DPlatoonRapidDeploymentSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6377–6397 | 6375 | `TextBoxes` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6399–6425 | 6375 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6427–6437 | 6375 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6443–6450 | 3857 | `FlyByHistory` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6445–6449 | 6443 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6451–6458 | 3857 | `FlyByStructure` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6453–6457 | 6451 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6459–6466 | 3857 | `FlyByCommendations` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6461–6465 | 6459 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6467–6474 | 3857 | `FlyByIncident` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6469–6473 | 6467 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6475–6482 | 3857 | `FlyByForce` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6477–6481 | 6475 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6483–6490 | 3857 | `FlyByDeadlyForce` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6485–6489 | 6483 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6491–6498 | 3857 | `FlyByMV` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6493–6497 | 6491 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6499–6506 | 3857 | `FlyByPM` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6501–6505 | 6499 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6507–6514 | 3857 | `FlyByPS` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6509–6513 | 6507 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6515–6522 | 3857 | `FlyByPC` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6517–6521 | 6515 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6523–6530 | 3857 | `FlyByBarricade` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6525–6529 | 6523 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6531–6538 | 3857 | `FlyByHostage` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6533–6537 | 6531 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6539–6546 | 3857 | `FlyByHighRisk` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6541–6545 | 6539 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6547–6554 | 3857 | `FlyByDignitary` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6549–6553 | 6547 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6555–6562 | 3857 | `FlyByRapidDeployment` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6557–6561 | 6555 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6563–6570 | 3857 | `DPSFlyByCommendations` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6565–6569 | 6563 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6571–6578 | 3857 | `DPSFlyByIncident` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6573–6577 | 6571 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6579–6586 | 3857 | `DPCFlyByIncident` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6581–6585 | 6579 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6598–6677 | 3857 | `TMStealthText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6600–6605 | 6598 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6607–6632 | 6598 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6634–6665 | 6598 | `Buttons` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6667–6676 | 6598 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6682–6761 | 3857 | `TMStealthMovementText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6684–6689 | 6682 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6691–6716 | 6682 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6718–6749 | 6682 | `Buttons` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6751–6760 | 6682 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6762–6835 | 3857 | `TMStealthMovementSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6764–6789 | 6762 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6791–6822 | 6762 | `Buttons` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6824–6834 | 6762 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6836–6914 | 3857 | `TMStealthMovementDialog` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6838–6863 | 6836 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6865–6896 | 6836 | `Buttons` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6898–6907 | 6836 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6908–6913 | 6836 | `VoiceOvers` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6919–6998 | 3857 | `TMRoomClearingText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6921–6926 | 6919 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6928–6953 | 6919 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6955–6986 | 6919 | `Buttons` | 16 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6988–6997 | 6919 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 6999–7078 | 3857 | `TMRoomClearingMovie` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7001–7006 | 6999 | `Movies` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7008–7033 | 6999 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7035–7066 | 6999 | `Buttons` | 16 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7068–7077 | 6999 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7083–7161 | 3857 | `TMTwoManOpenDoorText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7085–7090 | 7083 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7091–7116 | 7083 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7118–7149 | 7083 | `Buttons` | 16 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7151–7160 | 7083 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7162–7235 | 3857 | `TMTwoManOpenDoorSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7164–7189 | 7162 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7191–7222 | 7162 | `Buttons` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7224–7234 | 7162 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7236–7309 | 3857 | `TMTwoManOpenDoorSlide2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7238–7263 | 7236 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7265–7296 | 7236 | `Buttons` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7298–7308 | 7236 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7310–7383 | 3857 | `TMTwoManOpenDoorSlide3` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7312–7337 | 7310 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7339–7370 | 7310 | `Buttons` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7372–7382 | 7310 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7384–7457 | 3857 | `TMTwoManOpenDoorSlide4` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7386–7411 | 7384 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7413–7444 | 7384 | `Buttons` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7446–7456 | 7384 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7462–7540 | 3857 | `TMFourManOpenDoorText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7464–7469 | 7462 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7470–7495 | 7462 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7497–7528 | 7462 | `Buttons` | 16 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7530–7539 | 7462 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7541–7614 | 3857 | `TMFourManOpenDoorSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7543–7568 | 7541 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7570–7601 | 7541 | `Buttons` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7603–7613 | 7541 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7615–7688 | 3857 | `TMFourManOpenDoorSlide2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7617–7642 | 7615 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7644–7675 | 7615 | `Buttons` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7677–7687 | 7615 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7689–7762 | 3857 | `TMFourManOpenDoorSlide3` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7691–7716 | 7689 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7718–7749 | 7689 | `Buttons` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7751–7761 | 7689 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7763–7836 | 3857 | `TMFourManOpenDoorSlide4` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7765–7790 | 7763 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7792–7823 | 7763 | `Buttons` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7825–7835 | 7763 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7841–7920 | 3857 | `TMHallwaysText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7843–7848 | 7841 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7850–7875 | 7841 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7877–7908 | 7841 | `Buttons` | 16 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7910–7919 | 7841 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7921–7994 | 3857 | `TMHallwaysSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7923–7948 | 7921 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7950–7981 | 7921 | `Buttons` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7983–7993 | 7921 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7995–8068 | 3857 | `TMHallwaysSlide2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 7997–8022 | 7995 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8024–8055 | 7995 | `Buttons` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8057–8067 | 7995 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8069–8148 | 3857 | `TMHallwaysMovie` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8072–8077 | 8069 | `Movies` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8078–8103 | 8069 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8105–8136 | 8069 | `Buttons` | 16 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8138–8147 | 8069 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8153–8233 | 3857 | `TMStealthToBreachText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8155–8160 | 8153 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8161–8186 | 8153 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8188–8219 | 8153 | `Buttons` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8221–8232 | 8153 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8234–8307 | 3857 | `TMStealthToBreachSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8236–8261 | 8234 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8263–8294 | 8234 | `Buttons` | 16 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8296–8306 | 8234 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8308–8381 | 3857 | `TMStealthToBreachSlide2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8310–8335 | 8308 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8337–8368 | 8308 | `Buttons` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8370–8380 | 8308 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8382–8455 | 3857 | `TMStealthToBreachSlide3` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8384–8409 | 8382 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8411–8442 | 8382 | `Buttons` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8444–8454 | 8382 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8456–8529 | 3857 | `TMStealthToBreachSlide4` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8458–8483 | 8456 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8485–8516 | 8456 | `Buttons` | 16 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8518–8528 | 8456 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8534–8614 | 3857 | `TMStealthToContactText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8536–8541 | 8534 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8542–8567 | 8534 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8569–8600 | 8534 | `Buttons` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8602–8613 | 8534 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8615–8688 | 3857 | `TMStealthToContactSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8617–8642 | 8615 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8644–8675 | 8615 | `Buttons` | 16 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8677–8687 | 8615 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8689–8762 | 3857 | `TMStealthToContactSlide2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8691–8716 | 8689 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8718–8749 | 8689 | `Buttons` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8751–8761 | 8689 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8763–8836 | 3857 | `TMStealthToContactSlide3` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8765–8790 | 8763 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8792–8823 | 8763 | `Buttons` | 16 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8825–8835 | 8763 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8841–8920 | 3857 | `TMFlashlightText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8843–8848 | 8841 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8850–8875 | 8841 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8877–8908 | 8841 | `Buttons` | 16 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8910–8919 | 8841 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8921–8994 | 3857 | `TMFlashlightSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8923–8948 | 8921 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8950–8981 | 8921 | `Buttons` | 16 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8983–8993 | 8921 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8995–9074 | 3857 | `TMFlashlightMovie` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 8998–9003 | 8995 | `Movies` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9004–9029 | 8995 | `TextBoxes` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9031–9062 | 8995 | `Buttons` | 16 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9064–9073 | 8995 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9079–9156 | 3857 | `TMDynamicText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9081–9086 | 9079 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9088–9112 | 9079 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9114–9144 | 9079 | `Buttons` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9146–9155 | 9079 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9157–9228 | 3857 | `TMDynamicSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9159–9183 | 9157 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9185–9215 | 9157 | `Buttons` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9217–9227 | 9157 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9233–9310 | 3857 | `TMDynamicMovementText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9235–9240 | 9233 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9242–9266 | 9233 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9268–9298 | 9233 | `Buttons` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9300–9309 | 9233 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9311–9388 | 3857 | `TMDynamicMovementMovie` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9313–9318 | 9311 | `Movies` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9320–9344 | 9311 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9346–9376 | 9311 | `Buttons` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9378–9387 | 9311 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9393–9470 | 3857 | `TMPOEText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9395–9400 | 9393 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9402–9426 | 9393 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9428–9458 | 9393 | `Buttons` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9460–9469 | 9393 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9471–9542 | 3857 | `TMPOESlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9473–9497 | 9471 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9499–9529 | 9471 | `Buttons` | 16 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9531–9541 | 9471 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9543–9614 | 3857 | `TMPOESlide2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9545–9569 | 9543 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9571–9601 | 9543 | `Buttons` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9603–9613 | 9543 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9615–9686 | 3857 | `TMPOESlide3` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9617–9641 | 9615 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9643–9673 | 9615 | `Buttons` | 16 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9675–9685 | 9615 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9691–9768 | 3857 | `TMEntryText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9693–9698 | 9691 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9700–9724 | 9691 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9726–9756 | 9691 | `Buttons` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9758–9767 | 9691 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9769–9841 | 3857 | `TMEntrySlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9772–9796 | 9769 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9798–9828 | 9769 | `Buttons` | 16 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9830–9840 | 9769 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9842–9914 | 3857 | `TMEntrySlide2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9845–9869 | 9842 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9871–9901 | 9842 | `Buttons` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9903–9913 | 9842 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9915–9987 | 3857 | `TMEntrySlide3` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9918–9942 | 9915 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9944–9974 | 9915 | `Buttons` | 16 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9976–9986 | 9915 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9992–10069 | 3857 | `TMTwoManDoorEntryText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 9994–9999 | 9992 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10001–10025 | 9992 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10027–10057 | 9992 | `Buttons` | 16 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10059–10068 | 9992 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10070–10142 | 3857 | `TMTwoManDoorEntrySlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10073–10097 | 10070 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10099–10129 | 10070 | `Buttons` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10131–10141 | 10070 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10143–10215 | 3857 | `TMTwoManDoorEntrySlide2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10146–10170 | 10143 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10172–10202 | 10143 | `Buttons` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10204–10214 | 10143 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10216–10288 | 3857 | `TMTwoManDoorEntrySlide3` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10219–10243 | 10216 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10245–10275 | 10216 | `Buttons` | 18 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10277–10287 | 10216 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10289–10361 | 3857 | `TMTwoManDoorEntrySlide4` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10292–10316 | 10289 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10318–10348 | 10289 | `Buttons` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10350–10360 | 10289 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10362–10439 | 3857 | `TMTwoManDoorEntryDialog` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10365–10389 | 10362 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10391–10421 | 10362 | `Buttons` | 16 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10423–10432 | 10362 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10433–10438 | 10362 | `VoiceOvers` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10444–10521 | 3857 | `TMTwoManClosedDoorEntryText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10446–10451 | 10444 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10453–10477 | 10444 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10479–10509 | 10444 | `Buttons` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10511–10520 | 10444 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10522–10593 | 3857 | `TMTwoManClosedDoorEntrySlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10524–10548 | 10522 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10550–10580 | 10522 | `Buttons` | 16 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10582–10592 | 10522 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10594–10665 | 3857 | `TMTwoManClosedDoorEntrySlide2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10596–10620 | 10594 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10622–10652 | 10594 | `Buttons` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10654–10664 | 10594 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10666–10737 | 3857 | `TMTwoManClosedDoorEntrySlide3` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10668–10692 | 10666 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10694–10724 | 10666 | `Buttons` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10726–10736 | 10666 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10738–10809 | 3857 | `TMTwoManClosedDoorEntrySlide4` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10740–10764 | 10738 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10766–10796 | 10738 | `Buttons` | 16 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10798–10808 | 10738 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10814–10891 | 3857 | `TMFourManClosedDoorEntryText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10816–10821 | 10814 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10823–10847 | 10814 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10849–10879 | 10814 | `Buttons` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10881–10890 | 10814 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10892–10964 | 3857 | `TMFourManClosedDoorEntrySlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10895–10919 | 10892 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10921–10951 | 10892 | `Buttons` | 16 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10953–10963 | 10892 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10965–11037 | 3857 | `TMFourManClosedDoorEntrySlide2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10968–10992 | 10965 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 10994–11024 | 10965 | `Buttons` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11026–11036 | 10965 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11038–11110 | 3857 | `TMFourManClosedDoorEntrySlide3` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11041–11065 | 11038 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11067–11097 | 11038 | `Buttons` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11099–11109 | 11038 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11111–11183 | 3857 | `TMFourManClosedDoorEntrySlide4` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11114–11138 | 11111 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11140–11170 | 11111 | `Buttons` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11172–11182 | 11111 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11184–11256 | 3857 | `TMFourManClosedDoorEntrySlide5` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11187–11211 | 11184 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11213–11243 | 11184 | `Buttons` | 16 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11245–11255 | 11184 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11261–11338 | 3857 | `TMFlashlightsDynamicText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11263–11268 | 11261 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11270–11294 | 11261 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11296–11326 | 11261 | `Buttons` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11328–11337 | 11261 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11339–11410 | 3857 | `TMFlashlightsDynamicSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11341–11365 | 11339 | `TextBoxes` | 17 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11367–11397 | 11339 | `Buttons` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11399–11409 | 11339 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11415–11478 | 3857 | `TMStairwellsText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11417–11422 | 11415 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11424–11441 | 11415 | `TextBoxes` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11443–11466 | 11415 | `Buttons` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11468–11477 | 11415 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11479–11536 | 3857 | `TMStairwellsSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11481–11498 | 11479 | `TextBoxes` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11500–11523 | 11479 | `Buttons` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11525–11535 | 11479 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11541–11604 | 3857 | `TMSlicingThePieText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11543–11548 | 11541 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11550–11567 | 11541 | `TextBoxes` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11569–11592 | 11541 | `Buttons` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11594–11603 | 11541 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11605–11668 | 3857 | `TMSlicingThePieMovie` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11607–11612 | 11605 | `Movies` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11614–11631 | 11605 | `TextBoxes` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11633–11656 | 11605 | `Buttons` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11658–11667 | 11605 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11673–11736 | 3857 | `TMLeaningText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11675–11680 | 11673 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11682–11699 | 11673 | `TextBoxes` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11701–11724 | 11673 | `Buttons` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11726–11735 | 11673 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11737–11800 | 3857 | `TMLeaningMovie` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11739–11744 | 11737 | `Movies` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11746–11763 | 11737 | `TextBoxes` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11765–11788 | 11737 | `Buttons` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11790–11799 | 11737 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11805–11868 | 3857 | `TMCrouchingText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11807–11812 | 11805 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11814–11831 | 11805 | `TextBoxes` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11833–11856 | 11805 | `Buttons` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11858–11867 | 11805 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11869–11926 | 3857 | `TMCrouchingSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11871–11888 | 11869 | `TextBoxes` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11890–11913 | 11869 | `Buttons` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11915–11925 | 11869 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11929–11936 | 3857 | `FlyByStealth` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11931–11935 | 11929 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11937–11944 | 3857 | `FlyByStealthMove` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11939–11943 | 11937 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11945–11952 | 3857 | `FlyByRoomClearing` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11947–11951 | 11945 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11953–11960 | 3857 | `FlyBy2ManOpenDoor` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11955–11959 | 11953 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11961–11968 | 3857 | `FlyBy4ManOpenDoor` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11963–11967 | 11961 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11969–11976 | 3857 | `FlyByHallways` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11971–11975 | 11969 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11977–11984 | 3857 | `FlyByStlth2Breach` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11979–11983 | 11977 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11985–11992 | 3857 | `FlyByStlth2Contact` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11987–11991 | 11985 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11993–12000 | 3857 | `FlyByFlashlights` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 11995–11999 | 11993 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12001–12008 | 3857 | `FlyByDynamic` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12003–12007 | 12001 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12009–12016 | 3857 | `FlyByStairwells` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12011–12015 | 12009 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12017–12024 | 3857 | `FlyBySlicingPie` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12019–12023 | 12017 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12025–12032 | 3857 | `FlyByLeaning` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12027–12031 | 12025 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12033–12040 | 3857 | `FlyByCrouching` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12035–12039 | 12033 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12041–12048 | 3857 | `FlybyDynamic2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12043–12047 | 12041 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12049–12056 | 3857 | `FlyByDynamicMove` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12051–12055 | 12049 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12057–12064 | 3857 | `FlyByPOE` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12059–12063 | 12057 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12065–12072 | 3857 | `FlyByEntry` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12067–12071 | 12065 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12073–12080 | 3857 | `FlyBy2ManDoorEntry` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12075–12079 | 12073 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12081–12088 | 3857 | `FlyBy2ManClosedDoor` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12083–12087 | 12081 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12089–12096 | 3857 | `FlyBy4ManClosedDoor` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12091–12095 | 12089 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12097–12104 | 3857 | `FlyByFlashlightsDyn` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12099–12103 | 12097 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12105–12112 | 3857 | `FlyByStairwells2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12107–12111 | 12105 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12113–12120 | 3857 | `FlyBySlicingPie2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12115–12119 | 12113 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12121–12128 | 3857 | `FlyByLeaning2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12123–12127 | 12121 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12129–12136 | 3857 | `FlyByCrouching2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12131–12135 | 12129 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12137–12144 | 3857 | `FlyByStairwells3` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12139–12143 | 12137 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12145–12152 | 3857 | `FlyBySlicingPie3` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12147–12151 | 12145 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12153–12160 | 3857 | `FlyByLeaning3` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12155–12159 | 12153 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12161–12168 | 3857 | `FlyByCrouching3` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12163–12167 | 12161 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12178–12242 | 3857 | `TCEscalationText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12180–12185 | 12178 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12187–12205 | 12178 | `TextBoxes` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12207–12230 | 12178 | `Buttons` | 8 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12232–12241 | 12178 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12243–12301 | 3857 | `TCEscalationSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12245–12263 | 12243 | `TextBoxes` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12265–12288 | 12243 | `Buttons` | 9 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12290–12300 | 12243 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12302–12360 | 3857 | `TCEscalationSlide2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12304–12322 | 12302 | `TextBoxes` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12324–12347 | 12302 | `Buttons` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12349–12359 | 12302 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12361–12419 | 3857 | `TCEscalationSlide3` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12363–12381 | 12361 | `TextBoxes` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12383–12406 | 12361 | `Buttons` | 9 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12408–12418 | 12361 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12424–12496 | 3857 | `TCIncidentFundamentalsText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12426–12431 | 12424 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12433–12455 | 12424 | `TextBoxes` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12457–12484 | 12424 | `Buttons` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12486–12495 | 12424 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12497–12563 | 3857 | `TCIncidentFundamentalsSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12499–12521 | 12497 | `TextBoxes` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12523–12550 | 12497 | `Buttons` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12552–12562 | 12497 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12568–12640 | 3857 | `TCSuspectApprehensionText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12570–12575 | 12568 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12577–12599 | 12568 | `TextBoxes` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12601–12628 | 12568 | `Buttons` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12630–12639 | 12568 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12641–12707 | 3857 | `TCSuspectApprehensionSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12643–12665 | 12641 | `TextBoxes` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12667–12694 | 12641 | `Buttons` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12696–12706 | 12641 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12712–12784 | 3857 | `TCComplianceText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12714–12719 | 12712 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12721–12743 | 12712 | `TextBoxes` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12745–12772 | 12712 | `Buttons` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12774–12783 | 12712 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12785–12851 | 3857 | `TCComplianceSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12787–12809 | 12785 | `TextBoxes` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12811–12838 | 12785 | `Buttons` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12840–12850 | 12785 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12852–12923 | 3857 | `TCComplianceDialog` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12854–12876 | 12852 | `TextBoxes` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12878–12905 | 12852 | `Buttons` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12907–12916 | 12852 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12917–12922 | 12852 | `VoiceOvers` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12928–13000 | 3857 | `TCRestraintText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12930–12935 | 12928 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12937–12959 | 12928 | `TextBoxes` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12961–12988 | 12928 | `Buttons` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 12990–12999 | 12928 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13001–13067 | 3857 | `TCRestraintSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13003–13025 | 13001 | `TextBoxes` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13027–13054 | 13001 | `Buttons` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13056–13066 | 13001 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13068–13139 | 3857 | `TCRestraintDialog` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13070–13092 | 13068 | `TextBoxes` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13094–13121 | 13068 | `Buttons` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13123–13132 | 13068 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13133–13138 | 13068 | `VoiceOvers` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13144–13216 | 3857 | `TCEvacuationText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13146–13151 | 13144 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13153–13175 | 13144 | `TextBoxes` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13177–13204 | 13144 | `Buttons` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13206–13215 | 13144 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13217–13287 | 3857 | `TCEvacuationMovie` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13219–13222 | 13217 | `Movies` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13224–13246 | 13217 | `TextBoxes` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13248–13275 | 13217 | `Buttons` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13277–13286 | 13217 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13288–13359 | 3857 | `TCEvacuationDialog` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13290–13312 | 13288 | `TextBoxes` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13314–13341 | 13288 | `Buttons` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13343–13352 | 13288 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13353–13358 | 13288 | `VoiceOvers` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13364–13432 | 3857 | `TCCommunicationText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13366–13371 | 13364 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13373–13393 | 13364 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13395–13420 | 13364 | `Buttons` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13422–13431 | 13364 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13433–13495 | 3857 | `TCCommunicationSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13435–13455 | 13433 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13457–13482 | 13433 | `Buttons` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13484–13494 | 13433 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13500–13568 | 3857 | `TCCommandsText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13502–13507 | 13500 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13509–13529 | 13500 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13531–13556 | 13500 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13558–13567 | 13500 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13569–13631 | 3857 | `TCCommandsSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13571–13591 | 13569 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13593–13618 | 13569 | `Buttons` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13620–13630 | 13569 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13632–13694 | 3857 | `TCCommandsSlide2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13634–13654 | 13632 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13656–13681 | 13632 | `Buttons` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13683–13693 | 13632 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13695–13762 | 3857 | `TCCommandsDialog` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13697–13717 | 13695 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13719–13744 | 13695 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13746–13755 | 13695 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13756–13761 | 13695 | `VoiceOvers` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13767–13835 | 3857 | `TCInformationText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13769–13774 | 13767 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13776–13796 | 13767 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13798–13823 | 13767 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13825–13834 | 13767 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13836–13898 | 3857 | `TCInformationSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13838–13858 | 13836 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13860–13885 | 13836 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13887–13897 | 13836 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13899–13966 | 3857 | `TCInformationDialog` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13901–13921 | 13899 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13923–13948 | 13899 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13950–13959 | 13899 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13960–13965 | 13899 | `VoiceOvers` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13971–14039 | 3857 | `TCLessThanLethalText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13973–13978 | 13971 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 13980–14000 | 13971 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14002–14027 | 13971 | `Buttons` | 9 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14029–14038 | 13971 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14044–14112 | 3857 | `TCM4Text` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14046–14051 | 14044 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14053–14073 | 14044 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14075–14100 | 14044 | `Buttons` | 10 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14102–14111 | 14044 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14113–14175 | 3857 | `TCM4Slide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14115–14135 | 14113 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14137–14162 | 14113 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14164–14174 | 14113 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14176–14238 | 3857 | `TCM4Slide2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14178–14198 | 14176 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14200–14225 | 14176 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14227–14237 | 14176 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14243–14311 | 3857 | `TCCSText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14245–14250 | 14243 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14252–14272 | 14243 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14274–14299 | 14243 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14301–14310 | 14243 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14312–14374 | 3857 | `TCCSSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14314–14334 | 14312 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14336–14361 | 14312 | `Buttons` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14363–14373 | 14312 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14375–14437 | 3857 | `TCCSSlide2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14377–14397 | 14375 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14399–14424 | 14375 | `Buttons` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14426–14436 | 14375 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14438–14505 | 3857 | `TCCSDialog` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14440–14460 | 14438 | `TextBoxes` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14462–14487 | 14438 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14489–14498 | 14438 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14499–14504 | 14438 | `VoiceOvers` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14510–14582 | 3857 | `TCFirearmsText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14512–14517 | 14510 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14519–14541 | 14510 | `TextBoxes` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14543–14570 | 14510 | `Buttons` | 11 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14572–14581 | 14510 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14587–14659 | 3857 | `TCTacticalReloadText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14589–14594 | 14587 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14596–14618 | 14587 | `TextBoxes` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14620–14647 | 14587 | `Buttons` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14649–14658 | 14587 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14660–14730 | 3857 | `TCTacticalReloadMovie` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14662–14665 | 14660 | `Movies` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14667–14689 | 14660 | `TextBoxes` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14691–14718 | 14660 | `Buttons` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14720–14729 | 14660 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14735–14807 | 3857 | `TCSpeedReloadText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14737–14742 | 14735 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14744–14766 | 14735 | `TextBoxes` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14768–14795 | 14735 | `Buttons` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14797–14806 | 14735 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14808–14878 | 3857 | `TCSpeedReloadMovie` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14810–14813 | 14808 | `Movies` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14815–14837 | 14808 | `TextBoxes` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14839–14866 | 14808 | `Buttons` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14868–14877 | 14808 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14883–14955 | 3857 | `TCAmmoTypeText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14885–14890 | 14883 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14892–14914 | 14883 | `TextBoxes` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14916–14943 | 14883 | `Buttons` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14945–14954 | 14883 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14956–15022 | 3857 | `TCAmmoTypeSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14958–14980 | 14956 | `TextBoxes` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 14982–15009 | 14956 | `Buttons` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15011–15021 | 14956 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15023–15092 | 3857 | `TCAmmoTypeMovie` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15025–15028 | 15023 | `Movies` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15029–15051 | 15023 | `TextBoxes` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15053–15080 | 15023 | `Buttons` | 13 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15082–15091 | 15023 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15097–15169 | 3857 | `TCMuzzleControlText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15099–15104 | 15097 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15106–15128 | 15097 | `TextBoxes` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15130–15157 | 15097 | `Buttons` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15159–15168 | 15097 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15170–15236 | 3857 | `TCMuzzleControlSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15172–15194 | 15170 | `TextBoxes` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15196–15223 | 15170 | `Buttons` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15225–15235 | 15170 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15241–15315 | 3857 | `TCTacticalAidsText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15243–15248 | 15241 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15250–15273 | 15241 | `TextBoxes` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15275–15303 | 15241 | `Buttons` | 12 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15305–15314 | 15241 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15320–15394 | 3857 | `TCNFDText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15322–15327 | 15320 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15329–15352 | 15320 | `TextBoxes` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15354–15382 | 15320 | `Buttons` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15384–15393 | 15320 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15395–15463 | 3857 | `TCNFDSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15397–15420 | 15395 | `TextBoxes` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15422–15450 | 15395 | `Buttons` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15452–15462 | 15395 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15464–15537 | 3857 | `TCNFDDialog` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15466–15489 | 15464 | `TextBoxes` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15491–15519 | 15464 | `Buttons` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15521–15530 | 15464 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15531–15536 | 15464 | `VoiceOvers` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15542–15616 | 3857 | `TCC2Text` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15544–15549 | 15542 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15551–15574 | 15542 | `TextBoxes` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15576–15604 | 15542 | `Buttons` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15606–15615 | 15542 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15617–15685 | 3857 | `TCC2Slide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15619–15642 | 15617 | `TextBoxes` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15644–15672 | 15617 | `Buttons` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15674–15684 | 15617 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15686–15754 | 3857 | `TCC2Slide2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15688–15711 | 15686 | `TextBoxes` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15713–15741 | 15686 | `Buttons` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15743–15753 | 15686 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15755–15828 | 3857 | `TCC2Dialog` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15757–15780 | 15755 | `TextBoxes` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15782–15810 | 15755 | `Buttons` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15812–15821 | 15755 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15822–15827 | 15755 | `VoiceOvers` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15833–15907 | 3857 | `TCCSTAText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15835–15840 | 15833 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15842–15865 | 15833 | `TextBoxes` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15867–15895 | 15833 | `Buttons` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15897–15906 | 15833 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15908–15976 | 3857 | `TCCSTASlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15910–15933 | 15908 | `TextBoxes` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15935–15963 | 15908 | `Buttons` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15965–15975 | 15908 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15977–16045 | 3857 | `TCCSTASlide2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 15979–16002 | 15977 | `TextBoxes` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16004–16032 | 15977 | `Buttons` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16034–16044 | 15977 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16046–16119 | 3857 | `TCCSTADialog` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16048–16071 | 16046 | `TextBoxes` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16073–16101 | 16046 | `Buttons` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16103–16112 | 16046 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16113–16118 | 16046 | `VoiceOvers` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16124–16198 | 3857 | `TCGlowStickText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16126–16131 | 16124 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16133–16156 | 16124 | `TextBoxes` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16158–16186 | 16124 | `Buttons` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16188–16197 | 16124 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16199–16267 | 3857 | `TCGlowStickSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16201–16224 | 16199 | `TextBoxes` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16226–16254 | 16199 | `Buttons` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16256–16266 | 16199 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16268–16341 | 3857 | `TCGlowStickDialog` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16270–16293 | 16268 | `TextBoxes` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16295–16323 | 16268 | `Buttons` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16325–16334 | 16268 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16335–16340 | 16268 | `VoiceOvers` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16346–16420 | 3857 | `TCToolKitText` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16348–16353 | 16346 | `ScrollTextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16355–16378 | 16346 | `TextBoxes` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16380–16408 | 16346 | `Buttons` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16410–16419 | 16346 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16421–16489 | 3857 | `TCToolKitSlide1` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16423–16446 | 16421 | `TextBoxes` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16448–16476 | 16421 | `Buttons` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16478–16488 | 16421 | `Sprites` | 3 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16490–16563 | 3857 | `TCToolKitDialog` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16492–16515 | 16490 | `TextBoxes` | 15 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16517–16545 | 16490 | `Buttons` | 14 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16547–16556 | 16490 | `Sprites` | 2 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16557–16562 | 16490 | `VoiceOvers` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16567–16574 | 3857 | `FlyByEscalation` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16569–16573 | 16567 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16576–16583 | 3857 | `FlyByIncidentFundamentals` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16578–16582 | 16576 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16585–16592 | 3857 | `FlyBySuspectApprehension` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16587–16591 | 16585 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16594–16601 | 3857 | `FlyByCompliance` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16596–16600 | 16594 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16603–16610 | 3857 | `FlyByRestraint` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16605–16609 | 16603 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16612–16619 | 3857 | `FlyByEvacuation` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16614–16618 | 16612 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16621–16628 | 3857 | `FlyByCommunication` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16623–16627 | 16621 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16630–16637 | 3857 | `FlyByCommunication2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16632–16636 | 16630 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16639–16646 | 3857 | `FlyByCommands` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16641–16645 | 16639 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16648–16655 | 3857 | `FlyByInformation` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16650–16654 | 16648 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16657–16664 | 3857 | `FlyByLessThanLethal` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16659–16663 | 16657 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16666–16673 | 3857 | `FlyByLessThanLethal2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16668–16672 | 16666 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16675–16682 | 3857 | `FlyByLessThanLethal3` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16677–16681 | 16675 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16684–16691 | 3857 | `FlyByM4` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16686–16690 | 16684 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16693–16700 | 3857 | `FlyByCS` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16695–16699 | 16693 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16702–16709 | 3857 | `FlyByFirearms` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16704–16708 | 16702 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16711–16718 | 3857 | `FlyByFirearms2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16713–16717 | 16711 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16720–16727 | 3857 | `FlyByFirearms3` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16722–16726 | 16720 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16729–16736 | 3857 | `FlyByFirearms4` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16731–16735 | 16729 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16738–16745 | 3857 | `FlyByTacticalReload` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16740–16744 | 16738 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16747–16754 | 3857 | `FlyBySpeedReload` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16749–16753 | 16747 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16756–16763 | 3857 | `FlyByAmmoType` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16758–16762 | 16756 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16765–16772 | 3857 | `FlyByMuzzleControl` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16767–16771 | 16765 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16774–16781 | 3857 | `FlyByTacticalAids` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16776–16780 | 16774 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16783–16790 | 3857 | `FlyByTacticalAids2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16785–16789 | 16783 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16792–16799 | 3857 | `FlyByTacticalAids3` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16794–16798 | 16792 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16801–16808 | 3857 | `FlyByTacticalAids4` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16803–16807 | 16801 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16810–16817 | 3857 | `FlyByTacticalAids5` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16812–16816 | 16810 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16819–16826 | 3857 | `FlyByNFD` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16821–16825 | 16819 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16828–16835 | 3857 | `FlyByC2` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16830–16834 | 16828 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16837–16844 | 3857 | `FlyByCSTA` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16839–16843 | 16837 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16846–16853 | 3857 | `FlyByGlowStick` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16848–16852 | 16846 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16855–16862 | 3857 | `FlyByToolKit` | 0 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |
| 16857–16861 | 16855 | `TextBoxes` | 1 | L3/L4/L6 | Open | Education | D16/H7, D19/D22 |

### `Debrief`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 16871–17062 | 1 | `Debrief` | 0 | L3/L6 | Open | Shell | D16/H7 |
| 16873–17061 | 16871 | `DebriefMain` | 0 | L3/L6 | Open | Shell | D16/H7 |
| 16875–16878 | 16873 | `Background` | 1 | L3/L6 | Open | Shell | D16/H7 |
| 16880–16886 | 16873 | `VariableMovies` | 2 | L3/L6 | Open | Shell | D16/H7 |
| 16888–16897 | 16873 | `VariableSprites` | 5 | L3/L6 | Open | Shell | D16/H7 |
| 16899–16916 | 16873 | `VariableFrameSprites` | 11 | L3/L6 | Open | Shell | D16/H7 |
| 16918–16925 | 16873 | `TransparentBoxes` | 0 | L3/L6 | Open | Shell | D16/H7 |
| 16927–16996 | 16873 | `VariableTextBoxes` | 51 | L3/L6 | Open | Shell | D16/H7 |
| 16998–17050 | 16873 | `TextBoxes` | 31 | L3/L6 | Open | Shell | D16/H7 |
| 17053–17060 | 16873 | `Buttons` | 2 | L3/L6 | Open | Shell | D16/H7 |

### `CoopDebrief`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 17067–17258 | 1 | `CoopDebrief` | 0 | L5/L6 | Open | MP shell | M1..M4 |
| 17069–17257 | 17067 | `CoopDebriefMain` | 0 | L5/L6 | Open | MP shell | M1..M4 |
| 17071–17074 | 17069 | `Background` | 1 | L5/L6 | Open | MP shell | M1..M4 |
| 17076–17082 | 17069 | `VariableMovies` | 2 | L5/L6 | Open | MP shell | M1..M4 |
| 17084–17093 | 17069 | `VariableSprites` | 5 | L5/L6 | Open | MP shell | M1..M4 |
| 17095–17112 | 17069 | `VariableFrameSprites` | 11 | L5/L6 | Open | MP shell | M1..M4 |
| 17114–17121 | 17069 | `TransparentBoxes` | 0 | L5/L6 | Open | MP shell | M1..M4 |
| 17123–17192 | 17069 | `VariableTextBoxes` | 51 | L5/L6 | Open | MP shell | M1..M4 |
| 17194–17246 | 17069 | `TextBoxes` | 31 | L5/L6 | Open | MP shell | M1..M4 |
| 17249–17256 | 17069 | `Buttons` | 2 | L5/L6 | Open | MP shell | M1..M4 |

### `WONCoopDebrief`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 17263–17454 | 1 | `WONCoopDebrief` | 0 | L5/L6 | Open | MP shell | M1..M4 |
| 17265–17453 | 17263 | `WONCoopDebriefMain` | 0 | L5/L6 | Open | MP shell | M1..M4 |
| 17267–17270 | 17265 | `Background` | 1 | L5/L6 | Open | MP shell | M1..M4 |
| 17272–17278 | 17265 | `VariableMovies` | 2 | L5/L6 | Open | MP shell | M1..M4 |
| 17280–17289 | 17265 | `VariableSprites` | 5 | L5/L6 | Open | MP shell | M1..M4 |
| 17291–17308 | 17265 | `VariableFrameSprites` | 11 | L5/L6 | Open | MP shell | M1..M4 |
| 17310–17317 | 17265 | `TransparentBoxes` | 0 | L5/L6 | Open | MP shell | M1..M4 |
| 17319–17388 | 17265 | `VariableTextBoxes` | 51 | L5/L6 | Open | MP shell | M1..M4 |
| 17390–17442 | 17265 | `TextBoxes` | 31 | L5/L6 | Open | MP shell | M1..M4 |
| 17445–17452 | 17265 | `Buttons` | 2 | L5/L6 | Open | MP shell | M1..M4 |

### `CareerDebrief`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 17459–17649 | 1 | `CareerDebrief` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 17461–17648 | 17459 | `CareerDebriefMain` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 17463–17466 | 17461 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 17468–17474 | 17461 | `VariableMovies` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 17476–17485 | 17461 | `VariableSprites` | 4 | L3/L6 | Open | Career | D16/H7, D8 |
| 17487–17503 | 17461 | `VariableFrameSprites` | 11 | L3/L6 | Open | Career | D16/H7, D8 |
| 17505–17512 | 17461 | `TransparentBoxes` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 17514–17583 | 17461 | `VariableTextBoxes` | 52 | L3/L6 | Open | Career | D16/H7, D8 |
| 17585–17637 | 17461 | `TextBoxes` | 32 | L3/L6 | Open | Career | D16/H7, D8 |
| 17640–17647 | 17461 | `Buttons` | 2 | L3/L6 | Open | Career | D16/H7, D8 |

### `CareerLoseDebrief`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 17654–17844 | 1 | `CareerLoseDebrief` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 17656–17843 | 17654 | `CareerLoseDebriefMain` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 17658–17661 | 17656 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 17663–17669 | 17656 | `VariableMovies` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 17671–17680 | 17656 | `VariableSprites` | 4 | L3/L6 | Open | Career | D16/H7, D8 |
| 17682–17698 | 17656 | `VariableFrameSprites` | 11 | L3/L6 | Open | Career | D16/H7, D8 |
| 17700–17707 | 17656 | `TransparentBoxes` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 17709–17778 | 17656 | `VariableTextBoxes` | 52 | L3/L6 | Open | Career | D16/H7, D8 |
| 17780–17832 | 17656 | `TextBoxes` | 32 | L3/L6 | Open | Career | D16/H7, D8 |
| 17835–17842 | 17656 | `Buttons` | 2 | L3/L6 | Open | Career | D16/H7, D8 |

### `PlayerInfo`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 17852–17964 | 1 | `PlayerInfo` | 0 | L3/L6 | Open | Shell | D16/H7 |
| 17854–17963 | 17852 | `PIMain` | 0 | L3/L6 | Open | Shell | D16/H7 |
| 17856–17859 | 17854 | `Background` | 1 | L3/L6 | Open | Shell | D16/H7 |
| 17861–17867 | 17854 | `VariableFrameSprites` | 2 | L3/L6 | Open | Shell | D16/H7 |
| 17869–17885 | 17854 | `VariableSprites` | 11 | L3/L6 | Open | Shell | D16/H7 |
| 17887–17919 | 17854 | `VariableTextBoxes` | 27 | L3/L6 | Open | Shell | D16/H7 |
| 17921–17938 | 17854 | `TextBoxes` | 12 | L3/L6 | Open | Shell | D16/H7 |
| 17940–17947 | 17854 | `MenuTextEnteryBoxes` | 3 | L3/L6 | Open | Shell | D16/H7 |
| 17949–17962 | 17854 | `Buttons` | 8 | L3/L6 | Open | Shell | D16/H7 |

### `PlayerInfoCustomCareer`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 17966–18078 | 1 | `PlayerInfoCustomCareer` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 17968–18077 | 17966 | `PIMainCustomCareer` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 17970–17973 | 17968 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 17975–17981 | 17968 | `VariableFrameSprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 17983–17999 | 17968 | `VariableSprites` | 11 | L3/L6 | Open | Career | D16/H7, D8 |
| 18001–18033 | 17968 | `VariableTextBoxes` | 27 | L3/L6 | Open | Career | D16/H7, D8 |
| 18035–18052 | 17968 | `TextBoxes` | 12 | L3/L6 | Open | Career | D16/H7, D8 |
| 18054–18061 | 17968 | `MenuTextEnteryBoxes` | 3 | L3/L6 | Open | Career | D16/H7, D8 |
| 18063–18076 | 17968 | `Buttons` | 8 | L3/L6 | Open | Career | D16/H7, D8 |

### `SquadSelect`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 18084–18196 | 1 | `SquadSelect` | 0 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 18086–18195 | 18084 | `SquadMain` | 0 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 18088–18091 | 18086 | `Background` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 18093–18118 | 18086 | `VariableSprites` | 20 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 18120–18146 | 18086 | `VariableTextBoxes` | 20 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 18148–18163 | 18086 | `TextBoxes` | 9 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 18165–18177 | 18086 | `VariableScrollTextBoxes` | 8 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 18179–18193 | 18086 | `Buttons` | 9 | L3/L6 | Open | Roster | D16/H7, H2/D7 |

### `SquadSelectCustomCareer`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 18197–18309 | 1 | `SquadSelectCustomCareer` | 0 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 18199–18308 | 18197 | `SquadMainCustomCareer` | 0 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 18201–18204 | 18199 | `Background` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 18206–18231 | 18199 | `VariableSprites` | 20 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 18233–18259 | 18199 | `VariableTextBoxes` | 20 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 18261–18276 | 18199 | `TextBoxes` | 9 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 18278–18290 | 18199 | `VariableScrollTextBoxes` | 8 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 18292–18306 | 18199 | `Buttons` | 9 | L3/L6 | Open | Roster | D16/H7, H2/D7 |

### `Confirmation`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 18315–18418 | 1 | `Confirmation` | 0 | L3/L6 | Open | Shell | D16/H7 |
| 18317–18406 | 18315 | `ConfirmMain` | 0 | L3/L6 | Open | Shell | D16/H7 |
| 18319–18322 | 18317 | `Background` | 1 | L3/L6 | Open | Shell | D16/H7 |
| 18324–18339 | 18317 | `VariableSprites` | 10 | L3/L6 | Open | Shell | D16/H7 |
| 18341–18346 | 18317 | `VariableFrameSprites` | 1 | L3/L6 | Open | Shell | D16/H7 |
| 18348–18377 | 18317 | `VariableTextBoxes` | 22 | L3/L6 | Open | Shell | D16/H7 |
| 18379–18396 | 18317 | `TextBoxes` | 11 | L3/L6 | Open | Shell | D16/H7 |
| 18398–18405 | 18317 | `Buttons` | 2 | L3/L6 | Open | Shell | D16/H7 |
| 18407–18417 | 18315 | `ConfirmMenu` | 0 | L3/L6 | Open | Shell | D16/H7 |
| 18409–18416 | 18407 | `Buttons` | 2 | L3/L6 | Open | Shell | D16/H7 |

### `ConfirmationCustomCareer`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 18419–18521 | 1 | `ConfirmationCustomCareer` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 18421–18510 | 18419 | `ConfirmMainCustomCareer` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 18423–18426 | 18421 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18428–18443 | 18421 | `VariableSprites` | 10 | L3/L6 | Open | Career | D16/H7, D8 |
| 18445–18450 | 18421 | `VariableFrameSprites` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18452–18481 | 18421 | `VariableTextBoxes` | 22 | L3/L6 | Open | Career | D16/H7, D8 |
| 18483–18500 | 18421 | `TextBoxes` | 11 | L3/L6 | Open | Career | D16/H7, D8 |
| 18502–18509 | 18421 | `Buttons` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 18511–18520 | 18419 | `ConfirmMenuCustomCareer` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 18513–18519 | 18511 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |

### `CareerMission`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 18527–20551 | 1 | `CareerMission` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 18529–18599 | 18527 | `CareerMission_Main` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 18531–18534 | 18529 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18536–18589 | 18529 | `Buttons` | 40 | L3/L6 | Open | Career | D16/H7, D8 |
| 18591–18598 | 18529 | `TextBoxes` | 3 | L3/L6 | Open | Career | D16/H7, D8 |
| 18601–18621 | 18527 | `CareerElementHi` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 18603–18606 | 18601 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18608–18613 | 18601 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18615–18620 | 18601 | `Sprites` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18623–18643 | 18527 | `CareerActiveHi` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 18625–18628 | 18623 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18630–18635 | 18623 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18637–18642 | 18623 | `Sprites` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18645–18690 | 18527 | `CareerInfoNone` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 18647–18650 | 18645 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18660–18665 | 18645 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18674–18679 | 18645 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18692–18737 | 18527 | `CareerInfoAa` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 18694–18697 | 18692 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18699–18705 | 18692 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 18707–18712 | 18692 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18721–18726 | 18692 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18729–18736 | 18692 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18739–18772 | 18527 | `CareerSummaryA` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 18742–18747 | 18739 | `VariableScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18749–18754 | 18739 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18756–18762 | 18739 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 18764–18771 | 18739 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18774–18819 | 18527 | `CareerInfoBa` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 18776–18779 | 18774 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18781–18787 | 18774 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 18789–18794 | 18774 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18803–18808 | 18774 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18811–18818 | 18774 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18821–18854 | 18527 | `CareerSummaryB` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 18824–18829 | 18821 | `VariableScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18831–18836 | 18821 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18838–18844 | 18821 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 18846–18853 | 18821 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18856–18894 | 18527 | `CareerInfoCa` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 18858–18861 | 18856 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18863–18868 | 18856 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18870–18875 | 18856 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18877–18883 | 18856 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 18886–18893 | 18856 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18896–18929 | 18527 | `CareerSummaryC` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 18899–18904 | 18896 | `VariableScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18906–18912 | 18896 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 18914–18919 | 18896 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18921–18928 | 18896 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18931–18969 | 18527 | `CareerInfoDa` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 18933–18936 | 18931 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18938–18943 | 18931 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18945–18950 | 18931 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18952–18958 | 18931 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 18961–18968 | 18931 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18971–19004 | 18527 | `CareerSummaryD` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 18974–18979 | 18971 | `VariableScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18981–18987 | 18971 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 18989–18994 | 18971 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 18996–19003 | 18971 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19006–19044 | 18527 | `CareerInfoFa` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19008–19011 | 19006 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19013–19018 | 19006 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19020–19025 | 19006 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19027–19033 | 19006 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19036–19043 | 19006 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19046–19079 | 18527 | `CareerSummaryF` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19049–19054 | 19046 | `VariableScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19056–19061 | 19046 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19063–19069 | 19046 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19071–19078 | 19046 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19081–19119 | 18527 | `CareerInfoGa` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19083–19086 | 19081 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19088–19093 | 19081 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19095–19100 | 19081 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19102–19108 | 19081 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19111–19118 | 19081 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19121–19154 | 18527 | `CareerSummaryG` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19124–19129 | 19121 | `VariableScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19131–19136 | 19121 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19138–19144 | 19121 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19146–19153 | 19121 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19156–19194 | 18527 | `CareerInfoIa` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19158–19161 | 19156 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19163–19168 | 19156 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19170–19175 | 19156 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19177–19183 | 19156 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19186–19193 | 19156 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19196–19229 | 18527 | `CareerSummaryI` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19199–19204 | 19196 | `VariableScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19206–19211 | 19196 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19213–19219 | 19196 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19221–19228 | 19196 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19231–19269 | 18527 | `CareerInfoLa` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19233–19236 | 19231 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19238–19243 | 19231 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19245–19250 | 19231 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19252–19258 | 19231 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19261–19268 | 19231 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19271–19304 | 18527 | `CareerSummaryL` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19274–19279 | 19271 | `VariableScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19281–19286 | 19271 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19288–19294 | 19271 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19296–19303 | 19271 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19306–19343 | 18527 | `CareerInfoMa` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19308–19311 | 19306 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19313–19318 | 19306 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19320–19325 | 19306 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19327–19333 | 19306 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19335–19342 | 19306 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19345–19378 | 18527 | `CareerSummaryM` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19348–19353 | 19345 | `VariableScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19355–19360 | 19345 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19362–19368 | 19345 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19370–19377 | 19345 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19380–19417 | 18527 | `CareerInfoNa` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19382–19385 | 19380 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19387–19392 | 19380 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19394–19399 | 19380 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19401–19407 | 19380 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19409–19416 | 19380 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19419–19452 | 18527 | `CareerSummaryN` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19422–19427 | 19419 | `VariableScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19429–19434 | 19419 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19436–19442 | 19419 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19444–19451 | 19419 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19454–19492 | 18527 | `CareerInfoOa` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19456–19459 | 19454 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19461–19466 | 19454 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19468–19473 | 19454 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19475–19481 | 19454 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19484–19491 | 19454 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19494–19527 | 18527 | `CareerSummaryO` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19497–19502 | 19494 | `VariableScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19504–19509 | 19494 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19511–19517 | 19494 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19519–19526 | 19494 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19529–19567 | 18527 | `CareerInfoPa` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19531–19534 | 19529 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19536–19541 | 19529 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19543–19548 | 19529 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19550–19556 | 19529 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19559–19566 | 19529 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19569–19602 | 18527 | `CareerSummaryP` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19572–19577 | 19569 | `VariableScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19579–19584 | 19569 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19586–19592 | 19569 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19594–19601 | 19569 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19604–19642 | 18527 | `CareerInfoRa` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19606–19609 | 19604 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19611–19616 | 19604 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19618–19623 | 19604 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19625–19631 | 19604 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19634–19641 | 19604 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19644–19677 | 18527 | `CareerSummaryR` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19647–19652 | 19644 | `VariableScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19654–19659 | 19644 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19661–19667 | 19644 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19669–19676 | 19644 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19679–19717 | 18527 | `CareerInfoSa` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19681–19684 | 19679 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19686–19691 | 19679 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19693–19698 | 19679 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19700–19706 | 19679 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19709–19716 | 19679 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19719–19752 | 18527 | `CareerSummaryS` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19722–19727 | 19719 | `VariableScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19729–19734 | 19719 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19736–19742 | 19719 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19744–19751 | 19719 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19754–19792 | 18527 | `CareerInfoXa` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19756–19759 | 19754 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19761–19766 | 19754 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19768–19773 | 19754 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19775–19781 | 19754 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19784–19791 | 19754 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19794–19827 | 18527 | `CareerSummaryX` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19797–19802 | 19794 | `VariableScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19804–19809 | 19794 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19811–19817 | 19794 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19819–19826 | 19794 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19829–19867 | 18527 | `CareerInfoYa` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19831–19834 | 19829 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19836–19841 | 19829 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19843–19848 | 19829 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19850–19856 | 19829 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19859–19866 | 19829 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19869–19902 | 18527 | `CareerSummaryY` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19872–19877 | 19869 | `VariableScrollTextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19879–19884 | 19869 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19886–19892 | 19869 | `Sprites` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
| 19894–19901 | 19869 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19906–19927 | 18527 | `CareerShort_InfoA` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19908–19911 | 19906 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19913–19916 | 19906 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19918–19921 | 19906 | `Sprites` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19923–19926 | 19906 | `TransparentBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19929–19950 | 18527 | `CareerShort_InfoB` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19931–19934 | 19929 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19936–19939 | 19929 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19941–19944 | 19929 | `Sprites` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19946–19949 | 19929 | `TransparentBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19952–19973 | 18527 | `CareerShort_InfoC` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19954–19957 | 19952 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19959–19962 | 19952 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19964–19967 | 19952 | `Sprites` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19969–19972 | 19952 | `TransparentBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19975–19996 | 18527 | `CareerShort_InfoD` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 19977–19980 | 19975 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19982–19985 | 19975 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19987–19990 | 19975 | `Sprites` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19992–19995 | 19975 | `TransparentBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 19998–20019 | 18527 | `CareerShort_InfoF` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20000–20003 | 19998 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20005–20008 | 19998 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20010–20013 | 19998 | `Sprites` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20015–20018 | 19998 | `TransparentBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20021–20042 | 18527 | `CareerShort_InfoG` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20023–20026 | 20021 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20028–20031 | 20021 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20033–20036 | 20021 | `Sprites` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20038–20041 | 20021 | `TransparentBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20044–20065 | 18527 | `CareerShort_InfoI` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20046–20049 | 20044 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20051–20054 | 20044 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20056–20059 | 20044 | `Sprites` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20061–20064 | 20044 | `TransparentBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20067–20088 | 18527 | `CareerShort_InfoL` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20069–20072 | 20067 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20074–20077 | 20067 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20079–20082 | 20067 | `Sprites` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20084–20087 | 20067 | `TransparentBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20090–20111 | 18527 | `CareerShort_InfoM` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20092–20095 | 20090 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20097–20100 | 20090 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20102–20105 | 20090 | `Sprites` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20107–20110 | 20090 | `TransparentBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20113–20134 | 18527 | `CareerShort_InfoN` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20115–20118 | 20113 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20120–20123 | 20113 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20125–20128 | 20113 | `Sprites` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20130–20133 | 20113 | `TransparentBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20136–20157 | 18527 | `CareerShort_InfoO` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20138–20141 | 20136 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20143–20146 | 20136 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20148–20151 | 20136 | `Sprites` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20153–20156 | 20136 | `TransparentBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20159–20180 | 18527 | `CareerShort_InfoP` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20161–20164 | 20159 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20166–20169 | 20159 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20171–20174 | 20159 | `Sprites` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20176–20179 | 20159 | `TransparentBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20182–20203 | 18527 | `CareerShort_InfoR` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20184–20187 | 20182 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20189–20192 | 20182 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20194–20197 | 20182 | `Sprites` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20199–20202 | 20182 | `TransparentBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20205–20226 | 18527 | `CareerShort_InfoS` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20207–20210 | 20205 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20212–20215 | 20205 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20217–20220 | 20205 | `Sprites` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20222–20225 | 20205 | `TransparentBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20228–20249 | 18527 | `CareerShort_InfoW` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20230–20233 | 20228 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20235–20238 | 20228 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20240–20243 | 20228 | `Sprites` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20245–20248 | 20228 | `TransparentBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20251–20272 | 18527 | `CareerShort_InfoX` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20253–20256 | 20251 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20258–20261 | 20251 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20263–20266 | 20251 | `Sprites` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20268–20271 | 20251 | `TransparentBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20274–20295 | 18527 | `CareerShort_InfoY` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20276–20279 | 20274 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20281–20284 | 20274 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20286–20289 | 20274 | `Sprites` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20291–20294 | 20274 | `TransparentBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20298–20311 | 18527 | `CareerDivision1` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20300–20303 | 20298 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20305–20310 | 20298 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20312–20325 | 18527 | `CareerDivision2` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20314–20317 | 20312 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20319–20324 | 20312 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20326–20339 | 18527 | `CareerDivision3` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20328–20331 | 20326 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20333–20338 | 20326 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20340–20353 | 18527 | `CareerDivision4` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20342–20345 | 20340 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20347–20352 | 20340 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20354–20367 | 18527 | `CareerDivision5` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20356–20359 | 20354 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20361–20366 | 20354 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20368–20381 | 18527 | `CareerDivision6` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20370–20373 | 20368 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20375–20380 | 20368 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20382–20395 | 18527 | `CareerDivision7` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20384–20387 | 20382 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20389–20394 | 20382 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20396–20409 | 18527 | `CareerDivision8` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20398–20401 | 20396 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20403–20408 | 20396 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20410–20423 | 18527 | `CareerDivision9` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20412–20415 | 20410 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20417–20422 | 20410 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20424–20437 | 18527 | `CareerDivision10` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20426–20429 | 20424 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20431–20436 | 20424 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20438–20451 | 18527 | `CareerDivision11` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20440–20443 | 20438 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20445–20450 | 20438 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20452–20465 | 18527 | `CareerDivision12` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20454–20457 | 20452 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20459–20464 | 20452 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20466–20479 | 18527 | `CareerDivision13` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20468–20471 | 20466 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20473–20478 | 20466 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20480–20493 | 18527 | `CareerDivision14` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20482–20485 | 20480 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20487–20492 | 20480 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20494–20507 | 18527 | `CareerDivision15` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20496–20499 | 20494 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20501–20506 | 20494 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20508–20521 | 18527 | `CareerDivision16` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20510–20513 | 20508 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20515–20520 | 20508 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20522–20535 | 18527 | `CareerDivision17` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20524–20527 | 20522 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20529–20534 | 20522 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20536–20549 | 18527 | `CareerDivision18` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 20538–20541 | 20536 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 20543–20548 | 20536 | `TextBoxes` | 1 | L3/L6 | Open | Career | D16/H7, D8 |

### `CareerElement`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 20558–20861 | 1 | `CareerElement` | 0 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20560–20767 | 20558 | `CareerElementMain` | 0 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20562–20565 | 20560 | `Background` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20567–20599 | 20560 | `CareerElementDummy` | 0 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20569–20591 | 20567 | `VariableSprites` | 8 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20593–20598 | 20567 | `VariableFrameSprites` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20601–20614 | 20560 | `PlayerBioText` | 0 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20603–20606 | 20601 | `Background` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20608–20613 | 20601 | `VariableScrollTextBoxes` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20616–20648 | 20560 | `PlayerMedalDisplay` | 0 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20618–20621 | 20616 | `Background` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20623–20631 | 20616 | `VariableTextBoxes` | 4 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20633–20646 | 20616 | `VariableFrameSprites` | 8 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20650–20658 | 20560 | `PlayerLeadership` | 0 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20652–20657 | 20650 | `VariableScrollTextBoxes` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20660–20672 | 20560 | `VariableFrameSprites` | 8 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20674–20712 | 20560 | `VariableTextBoxes` | 26 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20715–20723 | 20560 | `TextBoxes` | 4 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20725–20733 | 20560 | `TransparentBoxes` | 0 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20735–20765 | 20560 | `Buttons` | 20 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20769–20789 | 20558 | `CareerMissionHi` | 0 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20771–20774 | 20769 | `Background` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20776–20781 | 20769 | `TextBoxes` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20783–20788 | 20769 | `Sprites` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20791–20811 | 20558 | `CareerActiveHi` | 0 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20793–20796 | 20791 | `Background` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20798–20803 | 20791 | `TextBoxes` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20805–20810 | 20791 | `Sprites` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20813–20826 | 20558 | `CareerBioText` | 0 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20815–20818 | 20813 | `Background` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20820–20825 | 20813 | `VariableScrollTextBoxes` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20828–20860 | 20558 | `CareerMedalDisplay` | 0 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20830–20833 | 20828 | `Background` | 1 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20835–20843 | 20828 | `VariableTextBoxes` | 4 | L3/L6 | Open | Roster | D16/H7, H2/D7 |
| 20845–20858 | 20828 | `VariableFrameSprites` | 8 | L3/L6 | Open | Roster | D16/H7, H2/D7 |

### `Van`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 20863–20893 | 1 | `Van` | 0 | L3/L6 | Open | Shell | D16/H7 |
| 20865–20892 | 20863 | `VanMain` | 0 | L3/L6 | Open | Shell | D16/H7 |
| 20867–20870 | 20865 | `Background` | 1 | L3/L6 | Open | Shell | D16/H7 |
| 20872–20877 | 20865 | `VariableMovies` | 1 | L3/L6 | Open | Shell | D16/H7 |
| 20879–20884 | 20865 | `VariableSprites` | 1 | L3/L6 | Open | Shell | D16/H7 |
| 20886–20891 | 20865 | `VoiceOvers` | 1 | L3/L6 | Open | Shell | D16/H7 |

### `PreBrief`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 20900–30449 | 1 | `PreBrief` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 20902–20927 | 20900 | `PreBriefMain` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 20904–20907 | 20902 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 20909–20916 | 20902 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 20918–20926 | 20902 | `Buttons` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 20929–20942 | 20900 | `PreBriefGearHi` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 20931–20934 | 20929 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 20936–20941 | 20929 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 20944–20957 | 20900 | `PreBriefActiveHi` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 20946–20949 | 20944 | `Background` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 20951–20956 | 20944 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 20959–20996 | 20900 | `CrimeMenuMissionA` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 20961–20966 | 20959 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 20968–20986 | 20959 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 20988–20995 | 20959 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 20998–21049 | 20900 | `EventMenuA` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21000–21007 | 20998 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21009–21020 | 20998 | `ScrollTextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21022–21040 | 20998 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21042–21048 | 20998 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21051–21098 | 20900 | `DemandMenuA` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21053–21060 | 21051 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21062–21069 | 21051 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21071–21089 | 21051 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21091–21097 | 21051 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21100–21151 | 20900 | `WitnessMenuA` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21102–21113 | 21100 | `TextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21115–21122 | 21100 | `ScrollTextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21124–21142 | 21100 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21144–21150 | 21100 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21153–21190 | 20900 | `WeaponMenuA` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21155–21160 | 21153 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21162–21180 | 21153 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21182–21189 | 21153 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21192–21229 | 20900 | `SuspectMenuA` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21194–21199 | 21192 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21201–21219 | 21192 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21221–21228 | 21192 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21231–21267 | 20900 | `HostageMenuA` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21233–21238 | 21231 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21240–21258 | 21231 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21260–21266 | 21231 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21269–21306 | 20900 | `LocationMenuA` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21271–21276 | 21269 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21278–21296 | 21269 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21298–21305 | 21269 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21308–21337 | 20900 | `FloorMenuA` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21310–21328 | 21308 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21330–21336 | 21308 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21339–21390 | 20900 | `AdvantageMenuA` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21341–21365 | 21339 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21367–21372 | 21339 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21374–21380 | 21339 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21382–21389 | 21339 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21392–21429 | 20900 | `ObjectivesMenuA` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21394–21400 | 21392 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21402–21420 | 21392 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21422–21428 | 21392 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21431–21468 | 20900 | `CrimeMenuMissionB` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21433–21438 | 21431 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21440–21458 | 21431 | `Buttons` | 7 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21460–21467 | 21431 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21470–21521 | 20900 | `EventMenuB` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21472–21479 | 21470 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21481–21492 | 21470 | `ScrollTextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21494–21512 | 21470 | `Buttons` | 7 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21514–21520 | 21470 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21523–21570 | 20900 | `DemandMenuB` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21525–21532 | 21523 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21534–21541 | 21523 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21543–21561 | 21523 | `Buttons` | 7 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21563–21569 | 21523 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21572–21623 | 20900 | `WitnessMenuB` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21574–21585 | 21572 | `TextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21587–21594 | 21572 | `ScrollTextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21596–21614 | 21572 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21616–21622 | 21572 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21625–21662 | 20900 | `WeaponMenuB` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21627–21632 | 21625 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21634–21652 | 21625 | `Buttons` | 7 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21654–21661 | 21625 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21664–21701 | 20900 | `SuspectMenuB` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21666–21671 | 21664 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21673–21691 | 21664 | `Buttons` | 7 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21693–21700 | 21664 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21703–21739 | 20900 | `HostageMenuB` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21705–21710 | 21703 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21712–21730 | 21703 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21732–21738 | 21703 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21741–21778 | 20900 | `LocationMenuB` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21743–21748 | 21741 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21750–21768 | 21741 | `Buttons` | 7 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21770–21777 | 21741 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21780–21809 | 20900 | `FloorMenuB` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21782–21800 | 21780 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21802–21808 | 21780 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21811–21863 | 20900 | `AdvantageMenuB` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21813–21837 | 21811 | `Buttons` | 11 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21839–21845 | 21811 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21847–21853 | 21811 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21855–21862 | 21811 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21865–21903 | 20900 | `ObjectivesMenuB` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21867–21874 | 21865 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21876–21894 | 21865 | `Buttons` | 7 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21896–21902 | 21865 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21905–21942 | 20900 | `CrimeMenuMissionC` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21907–21912 | 21905 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21914–21932 | 21905 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21934–21941 | 21905 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21944–21995 | 20900 | `EventMenuC` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21946–21953 | 21944 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21955–21966 | 21944 | `ScrollTextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21968–21986 | 21944 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21988–21994 | 21944 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21997–22048 | 20900 | `EventMenuC2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 21999–22006 | 21997 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22008–22019 | 21997 | `ScrollTextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22021–22039 | 21997 | `Buttons` | 11 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22041–22047 | 21997 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22050–22095 | 20900 | `EventMenuC3` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22052–22057 | 22050 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22059–22066 | 22050 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22068–22086 | 22050 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22088–22094 | 22050 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22097–22144 | 20900 | `DemandMenuC` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22099–22106 | 22097 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22108–22115 | 22097 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22117–22135 | 22097 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22137–22143 | 22097 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22146–22194 | 20900 | `WitnessMenuC` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22148–22157 | 22146 | `TextBoxes` | 4 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22159–22165 | 22146 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22167–22185 | 22146 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22187–22193 | 22146 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22196–22233 | 20900 | `WeaponMenuC` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22198–22203 | 22196 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22205–22223 | 22196 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22225–22232 | 22196 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22235–22272 | 20900 | `SuspectMenuC` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22237–22242 | 22235 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22244–22262 | 22235 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22264–22271 | 22235 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22274–22311 | 20900 | `SuspectMenuC2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22276–22281 | 22274 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22283–22301 | 22274 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22303–22310 | 22274 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22313–22354 | 20900 | `HostageMenuC` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22315–22322 | 22313 | `ScrollTextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22324–22342 | 22313 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22344–22353 | 22313 | `Sprites` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22356–22393 | 20900 | `LocationMenuC` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22358–22363 | 22356 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22365–22383 | 22356 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22385–22392 | 22356 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22395–22432 | 20900 | `FloorMenuC` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22397–22402 | 22395 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22404–22422 | 22395 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22424–22431 | 22395 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22434–22485 | 20900 | `AdvantageMenuC` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22436–22460 | 22434 | `Buttons` | 11 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22462–22468 | 22434 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22470–22475 | 22434 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22477–22484 | 22434 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22487–22527 | 20900 | `ObjectivesMenuC` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22489–22498 | 22487 | `TextBoxes` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22500–22518 | 22487 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22520–22526 | 22487 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22529–22566 | 20900 | `CrimeMenuMissionD` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22531–22536 | 22529 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22538–22556 | 22529 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22558–22565 | 22529 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22568–22619 | 20900 | `EventMenuD` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22570–22577 | 22568 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22579–22590 | 22568 | `ScrollTextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22592–22610 | 22568 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22612–22618 | 22568 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22621–22668 | 20900 | `DemandMenuD` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22623–22630 | 22621 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22632–22639 | 22621 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22641–22659 | 22621 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22661–22667 | 22621 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22670–22715 | 20900 | `WitnessMenuD` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22672–22679 | 22670 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22681–22686 | 22670 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22688–22706 | 22670 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22708–22714 | 22670 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22717–22756 | 20900 | `WeaponMenuD` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22719–22725 | 22717 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22727–22745 | 22717 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22747–22755 | 22717 | `Sprites` | 4 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22758–22795 | 20900 | `SuspectMenuD` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22760–22765 | 22758 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22767–22785 | 22758 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22787–22794 | 22758 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22797–22834 | 20900 | `SuspectMenuD2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22799–22804 | 22797 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22806–22824 | 22797 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22826–22833 | 22797 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22836–22877 | 20900 | `HostageMenuD` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22838–22845 | 22836 | `ScrollTextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22847–22865 | 22836 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22867–22876 | 22836 | `Sprites` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22879–22916 | 20900 | `HostageMenuD2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22881–22886 | 22879 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22888–22906 | 22879 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22908–22915 | 22879 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22918–22955 | 20900 | `LocationMenuD` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22920–22925 | 22918 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22927–22945 | 22918 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22947–22954 | 22918 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22957–22986 | 20900 | `FloorMenuD` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22959–22977 | 22957 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22979–22985 | 22957 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22988–23040 | 20900 | `AdvantageMenuD` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 22990–23014 | 22988 | `Buttons` | 13 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23016–23022 | 22988 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23024–23030 | 22988 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23032–23039 | 22988 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23042–23079 | 20900 | `ObjectivesMenuD` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23044–23050 | 23042 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23052–23070 | 23042 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23072–23078 | 23042 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23081–23118 | 20900 | `CrimeMenuMissionF` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23083–23088 | 23081 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23090–23108 | 23081 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23110–23117 | 23081 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23120–23171 | 20900 | `EventMenuF` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23122–23129 | 23120 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23131–23142 | 23120 | `ScrollTextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23144–23162 | 23120 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23164–23170 | 23120 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23173–23221 | 20900 | `EventMenuF2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23175–23181 | 23173 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23183–23192 | 23173 | `ScrollTextBoxes` | 4 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23194–23212 | 23173 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23214–23220 | 23173 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23223–23270 | 20900 | `DemandMenuF` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23225–23232 | 23223 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23234–23241 | 23223 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23243–23261 | 23223 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23263–23269 | 23223 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23272–23323 | 20900 | `WitnessMenuF` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23274–23285 | 23272 | `TextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23287–23294 | 23272 | `ScrollTextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23296–23314 | 23272 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23316–23322 | 23272 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23325–23362 | 20900 | `WeaponMenuF` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23327–23332 | 23325 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23334–23352 | 23325 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23354–23361 | 23325 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23364–23401 | 20900 | `SuspectMenuF` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23366–23371 | 23364 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23373–23391 | 23364 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23393–23400 | 23364 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23403–23440 | 20900 | `SuspectMenuF2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23405–23410 | 23403 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23412–23430 | 23403 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23432–23439 | 23403 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23442–23483 | 20900 | `HostageMenuF` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23444–23451 | 23442 | `ScrollTextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23453–23471 | 23442 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23473–23482 | 23442 | `Sprites` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23485–23524 | 20900 | `HostageMenuF2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23487–23493 | 23485 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23495–23513 | 23485 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23515–23523 | 23485 | `Sprites` | 4 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23526–23563 | 20900 | `LocationMenuF` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23528–23533 | 23526 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23535–23553 | 23526 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23555–23562 | 23526 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23565–23602 | 20900 | `FloorMenuF` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23567–23572 | 23565 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23574–23592 | 23565 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23594–23601 | 23565 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23604–23641 | 20900 | `FloorMenuF2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23606–23611 | 23604 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23613–23631 | 23604 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23633–23640 | 23604 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23643–23680 | 20900 | `FloorMenuF3` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23645–23650 | 23643 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23652–23670 | 23643 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23672–23679 | 23643 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23682–23719 | 20900 | `FloorMenuF4` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23684–23689 | 23682 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23691–23709 | 23682 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23711–23718 | 23682 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23721–23772 | 20900 | `AdvantageMenuF` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23723–23747 | 23721 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23749–23755 | 23721 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23757–23762 | 23721 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23764–23771 | 23721 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23774–23816 | 20900 | `ObjectivesMenuF` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23776–23787 | 23774 | `TextBoxes` | 7 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23789–23807 | 23774 | `Buttons` | 7 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23809–23815 | 23774 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23818–23855 | 20900 | `CrimeMenuMissionG` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23820–23825 | 23818 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23827–23845 | 23818 | `Buttons` | 7 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23847–23854 | 23818 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23857–23908 | 20900 | `EventMenuG` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23859–23866 | 23857 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23868–23879 | 23857 | `ScrollTextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23881–23899 | 23857 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23901–23907 | 23857 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23910–23955 | 20900 | `EventMenuG2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23912–23917 | 23910 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23919–23926 | 23910 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23928–23946 | 23910 | `Buttons` | 7 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23948–23954 | 23910 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23957–24004 | 20900 | `DemandMenuG` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23959–23966 | 23957 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23968–23975 | 23957 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23977–23995 | 23957 | `Buttons` | 7 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 23997–24003 | 23957 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24006–24057 | 20900 | `WitnessMenuG` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24008–24019 | 24006 | `TextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24021–24028 | 24006 | `ScrollTextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24030–24048 | 24006 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24050–24056 | 24006 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24059–24096 | 20900 | `WeaponMenuG` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24061–24066 | 24059 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24068–24086 | 24059 | `Buttons` | 7 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24088–24095 | 24059 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24098–24134 | 20900 | `SuspectMenuG` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24100–24105 | 24098 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24107–24125 | 24098 | `Buttons` | 7 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24127–24133 | 24098 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24136–24172 | 20900 | `HostageMenuG` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24138–24143 | 24136 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24145–24163 | 24136 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24165–24171 | 24136 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24174–24211 | 20900 | `LocationMenuG` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24176–24181 | 24174 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24183–24201 | 24174 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24203–24210 | 24174 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24213–24250 | 20900 | `FloorMenuG` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24215–24220 | 24213 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24222–24240 | 24213 | `Buttons` | 7 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24242–24249 | 24213 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24252–24304 | 20900 | `AdvantageMenuG` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24254–24278 | 24252 | `Buttons` | 11 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24280–24286 | 24252 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24288–24294 | 24252 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24296–24303 | 24252 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24306–24344 | 20900 | `ObjectivesMenuG` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24308–24315 | 24306 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24317–24335 | 24306 | `Buttons` | 7 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24337–24343 | 24306 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24346–24383 | 20900 | `CrimeMenuMissionI` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24348–24353 | 24346 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24355–24373 | 24346 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24375–24382 | 24346 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24385–24436 | 20900 | `EventMenuI` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24387–24394 | 24385 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24396–24407 | 24385 | `ScrollTextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24409–24427 | 24385 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24429–24435 | 24385 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24438–24489 | 20900 | `EventMenuI2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24440–24447 | 24438 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24449–24460 | 24438 | `ScrollTextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24462–24480 | 24438 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24482–24488 | 24438 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24491–24538 | 20900 | `DemandMenuI` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24493–24500 | 24491 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24502–24509 | 24491 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24511–24529 | 24491 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24531–24537 | 24491 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24540–24591 | 20900 | `WitnessMenuI` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24542–24553 | 24540 | `TextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24555–24562 | 24540 | `ScrollTextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24564–24582 | 24540 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24584–24590 | 24540 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24593–24632 | 20900 | `WeaponMenuI` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24595–24601 | 24593 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24603–24621 | 24593 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24623–24631 | 24593 | `Sprites` | 4 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24634–24671 | 20900 | `SuspectMenuI` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24636–24641 | 24634 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24643–24661 | 24634 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24663–24670 | 24634 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24673–24710 | 20900 | `SuspectMenuI2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24675–24680 | 24673 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24682–24700 | 24673 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24702–24709 | 24673 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24712–24749 | 20900 | `SuspectMenuI3` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24714–24719 | 24712 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24721–24739 | 24712 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24741–24748 | 24712 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24751–24792 | 20900 | `HostageMenuI` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24753–24760 | 24751 | `ScrollTextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24762–24780 | 24751 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24782–24791 | 24751 | `Sprites` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24794–24835 | 20900 | `HostageMenuI2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24796–24803 | 24794 | `ScrollTextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24805–24823 | 24794 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24825–24834 | 24794 | `Sprites` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24837–24878 | 20900 | `HostageMenuI3` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24839–24846 | 24837 | `ScrollTextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24848–24866 | 24837 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24868–24877 | 24837 | `Sprites` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24880–24921 | 20900 | `HostageMenuI4` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24882–24889 | 24880 | `ScrollTextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24891–24909 | 24880 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24911–24920 | 24880 | `Sprites` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24923–24960 | 20900 | `LocationMenuI` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24925–24930 | 24923 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24932–24950 | 24923 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24952–24959 | 24923 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24962–24999 | 20900 | `FloorMenuI` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24964–24969 | 24962 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24971–24989 | 24962 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 24991–24998 | 24962 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25001–25038 | 20900 | `FloorMenuI2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25003–25008 | 25001 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25010–25028 | 25001 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25030–25037 | 25001 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25040–25092 | 20900 | `AdvantageMenuI` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25042–25066 | 25040 | `Buttons` | 12 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25068–25074 | 25040 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25076–25082 | 25040 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25084–25091 | 25040 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25094–25138 | 20900 | `ObjectivesMenuI` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25096–25109 | 25094 | `TextBoxes` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25111–25129 | 25094 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25131–25137 | 25094 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25140–25177 | 20900 | `CrimeMenuMissionL` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25142–25147 | 25140 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25149–25167 | 25140 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25169–25176 | 25140 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25179–25230 | 20900 | `EventMenuL` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25181–25188 | 25179 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25190–25201 | 25179 | `ScrollTextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25203–25221 | 25179 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25223–25229 | 25179 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25232–25279 | 20900 | `DemandMenuL` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25234–25241 | 25232 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25243–25250 | 25232 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25252–25270 | 25232 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25272–25278 | 25232 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25281–25326 | 20900 | `WitnessMenuL` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25283–25290 | 25281 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25292–25297 | 25281 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25299–25317 | 25281 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25319–25325 | 25281 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25328–25365 | 20900 | `WeaponMenuL` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25330–25335 | 25328 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25337–25355 | 25328 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25357–25364 | 25328 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25367–25404 | 20900 | `SuspectMenuL` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25369–25374 | 25367 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25376–25394 | 25367 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25396–25403 | 25367 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25406–25443 | 20900 | `HostageMenuL` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25408–25413 | 25406 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25415–25433 | 25406 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25435–25442 | 25406 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25445–25482 | 20900 | `LocationMenuL` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25447–25452 | 25445 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25454–25472 | 25445 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25474–25481 | 25445 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25484–25513 | 20900 | `FloorMenuL` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25486–25504 | 25484 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25506–25512 | 25484 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25515–25566 | 20900 | `AdvantageMenuL` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25517–25541 | 25515 | `Buttons` | 11 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25543–25549 | 25515 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25551–25556 | 25515 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25558–25565 | 25515 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25568–25606 | 20900 | `ObjectivesMenuL` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25570–25577 | 25568 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25579–25597 | 25568 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25599–25605 | 25568 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25608–25645 | 20900 | `CrimeMenuMissionM` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25610–25615 | 25608 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25617–25635 | 25608 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25637–25644 | 25608 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25647–25695 | 20900 | `EventMenuM` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25649–25655 | 25647 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25657–25666 | 25647 | `ScrollTextBoxes` | 4 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25668–25686 | 25647 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25688–25694 | 25647 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25697–25744 | 20900 | `DemandMenuM` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25699–25706 | 25697 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25708–25715 | 25697 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25717–25735 | 25697 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25737–25743 | 25697 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25746–25791 | 20900 | `WitnessMenuM` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25748–25755 | 25746 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25757–25762 | 25746 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25764–25782 | 25746 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25784–25790 | 25746 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25793–25829 | 20900 | `WeaponMenuM` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25795–25800 | 25793 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25802–25820 | 25793 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25822–25828 | 25793 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25831–25868 | 20900 | `SuspectMenuM` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25833–25838 | 25831 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25840–25858 | 25831 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25860–25867 | 25831 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25870–25907 | 20900 | `SuspectMenuM2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25872–25877 | 25870 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25879–25897 | 25870 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25899–25906 | 25870 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25909–25946 | 20900 | `SuspectMenuM3` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25911–25916 | 25909 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25918–25936 | 25909 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25938–25945 | 25909 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25948–25985 | 20900 | `SuspectMenuM4` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25950–25955 | 25948 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25957–25975 | 25948 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25977–25984 | 25948 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25987–26023 | 20900 | `HostageMenuM` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25989–25994 | 25987 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 25996–26014 | 25987 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26016–26022 | 25987 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26025–26062 | 20900 | `LocationMenuM` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26027–26032 | 26025 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26034–26052 | 26025 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26054–26061 | 26025 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26064–26093 | 20900 | `FloorMenuM` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26066–26084 | 26064 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26086–26092 | 26064 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26095–26147 | 20900 | `AdvantageMenuM` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26097–26121 | 26095 | `Buttons` | 12 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26123–26129 | 26095 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26131–26137 | 26095 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26139–26146 | 26095 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26149–26189 | 20900 | `ObjectivesMenuM` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26151–26160 | 26149 | `TextBoxes` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26162–26180 | 26149 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26182–26188 | 26149 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26191–26228 | 20900 | `CrimeMenuMissionN` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26193–26198 | 26191 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26200–26218 | 26191 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26220–26227 | 26191 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26230–26281 | 20900 | `EventMenuN` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26232–26239 | 26230 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26241–26252 | 26230 | `ScrollTextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26254–26272 | 26230 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26274–26280 | 26230 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26283–26331 | 20900 | `EventMenuN2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26285–26291 | 26283 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26293–26302 | 26283 | `ScrollTextBoxes` | 4 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26304–26322 | 26283 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26324–26330 | 26283 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26333–26380 | 20900 | `DemandMenuN` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26335–26342 | 26333 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26344–26351 | 26333 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26353–26371 | 26333 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26373–26379 | 26333 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26382–26430 | 20900 | `WitnessMenuN` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26384–26393 | 26382 | `TextBoxes` | 4 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26395–26401 | 26382 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26403–26421 | 26382 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26423–26429 | 26382 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26432–26473 | 20900 | `WeaponMenuN` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26434–26441 | 26432 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26443–26461 | 26432 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26463–26472 | 26432 | `Sprites` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26475–26512 | 20900 | `SuspectMenuN` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26477–26482 | 26475 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26484–26502 | 26475 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26504–26511 | 26475 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26514–26551 | 20900 | `SuspectMenuN2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26516–26521 | 26514 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26523–26541 | 26514 | `Buttons` | 11 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26543–26550 | 26514 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26553–26590 | 20900 | `SuspectMenuN3` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26555–26560 | 26553 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26562–26580 | 26553 | `Buttons` | 11 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26582–26589 | 26553 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26592–26629 | 20900 | `SuspectMenuN4` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26594–26599 | 26592 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26601–26619 | 26592 | `Buttons` | 11 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26621–26628 | 26592 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26631–26668 | 20900 | `SuspectMenuN5` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26633–26638 | 26631 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26640–26658 | 26631 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26660–26667 | 26631 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26670–26711 | 20900 | `HostageMenuN` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26672–26679 | 26670 | `ScrollTextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26681–26699 | 26670 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26701–26710 | 26670 | `Sprites` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26713–26754 | 20900 | `HostageMenuN2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26715–26722 | 26713 | `ScrollTextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26724–26742 | 26713 | `Buttons` | 11 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26744–26753 | 26713 | `Sprites` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26756–26793 | 20900 | `HostageMenuN3` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26758–26763 | 26756 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26765–26783 | 26756 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26785–26792 | 26756 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26795–26832 | 20900 | `LocationMenuN` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26797–26802 | 26795 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26804–26822 | 26795 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26824–26831 | 26795 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26834–26863 | 20900 | `FloorMenuN` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26836–26854 | 26834 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26856–26862 | 26834 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26865–26916 | 20900 | `AdvantageMenuN` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26867–26891 | 26865 | `Buttons` | 11 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26893–26899 | 26865 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26901–26906 | 26865 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26908–26915 | 26865 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26918–26964 | 20900 | `ObjectivesMenuN` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26920–26935 | 26918 | `TextBoxes` | 11 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26937–26955 | 26918 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26957–26963 | 26918 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26966–27002 | 20900 | `ObjectivesMenuN2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26968–26973 | 26966 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26975–26993 | 26966 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 26995–27001 | 26966 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27004–27041 | 20900 | `CrimeMenuMissionO` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27006–27011 | 27004 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27013–27031 | 27004 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27033–27040 | 27004 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27043–27088 | 20900 | `EventMenuO` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27045–27050 | 27043 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27052–27059 | 27043 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27061–27079 | 27043 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27081–27087 | 27043 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27090–27137 | 20900 | `DemandMenuO` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27092–27099 | 27090 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27101–27108 | 27090 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27110–27128 | 27090 | `Buttons` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27130–27136 | 27090 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27139–27190 | 20900 | `WitnessMenuO` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27141–27152 | 27139 | `TextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27154–27161 | 27139 | `ScrollTextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27163–27181 | 27139 | `Buttons` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27183–27189 | 27139 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27192–27229 | 20900 | `WeaponMenuO` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27194–27199 | 27192 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27201–27219 | 27192 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27221–27228 | 27192 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27231–27268 | 20900 | `SuspectMenuO` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27233–27238 | 27231 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27240–27258 | 27231 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27260–27267 | 27231 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27270–27306 | 20900 | `HostageMenuO` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27272–27277 | 27270 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27279–27297 | 27270 | `Buttons` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27299–27305 | 27270 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27308–27345 | 20900 | `LocationMenuO` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27310–27315 | 27308 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27317–27335 | 27308 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27337–27344 | 27308 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27347–27376 | 20900 | `FloorMenuO` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27349–27367 | 27347 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27369–27375 | 27347 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27378–27429 | 20900 | `AdvantageMenuO` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27380–27404 | 27378 | `Buttons` | 7 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27406–27411 | 27378 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27413–27419 | 27378 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27421–27428 | 27378 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27431–27470 | 20900 | `ObjectivesMenuO` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27433–27441 | 27431 | `TextBoxes` | 4 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27443–27461 | 27431 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27463–27469 | 27431 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27472–27509 | 20900 | `CrimeMenuMissionP` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27474–27479 | 27472 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27481–27499 | 27472 | `Buttons` | 4 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27501–27508 | 27472 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27511–27562 | 20900 | `EventMenuP` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27513–27520 | 27511 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27522–27533 | 27511 | `ScrollTextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27535–27553 | 27511 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27555–27561 | 27511 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27564–27615 | 20900 | `EventMenuP2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27566–27573 | 27564 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27575–27586 | 27564 | `ScrollTextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27588–27606 | 27564 | `Buttons` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27608–27614 | 27564 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27617–27668 | 20900 | `EventMenuP3` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27619–27626 | 27617 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27628–27639 | 27617 | `ScrollTextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27641–27659 | 27617 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27661–27667 | 27617 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27670–27717 | 20900 | `DemandMenuP` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27672–27679 | 27670 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27681–27688 | 27670 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27690–27708 | 27670 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27710–27716 | 27670 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27719–27770 | 20900 | `WitnessMenuP` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27721–27732 | 27719 | `TextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27734–27741 | 27719 | `ScrollTextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27743–27761 | 27719 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27763–27769 | 27719 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27772–27809 | 20900 | `WeaponMenuP` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27774–27779 | 27772 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27781–27799 | 27772 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27801–27808 | 27772 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27811–27847 | 20900 | `SuspectMenuP` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27813–27818 | 27811 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27820–27838 | 27811 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27840–27846 | 27811 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27849–27885 | 20900 | `HostageMenuP` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27851–27856 | 27849 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27858–27876 | 27849 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27878–27884 | 27849 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27887–27924 | 20900 | `LocationMenuP` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27889–27894 | 27887 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27896–27914 | 27887 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27916–27923 | 27887 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27926–27963 | 20900 | `FloorMenuP` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27928–27933 | 27926 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27935–27953 | 27926 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27955–27962 | 27926 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27965–28002 | 20900 | `FloorMenuP2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27967–27972 | 27965 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27974–27992 | 27965 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 27994–28001 | 27965 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28004–28056 | 20900 | `AdvantageMenuP` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28006–28030 | 28004 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28032–28038 | 28004 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28040–28046 | 28004 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28048–28055 | 28004 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28058–28096 | 20900 | `ObjectivesMenuP` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28060–28067 | 28058 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28069–28087 | 28058 | `Buttons` | 4 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28089–28095 | 28058 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28098–28135 | 20900 | `CrimeMenuMissionR` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28100–28105 | 28098 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28107–28125 | 28098 | `Buttons` | 7 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28127–28134 | 28098 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28137–28188 | 20900 | `EventMenuR` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28139–28146 | 28137 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28148–28159 | 28137 | `ScrollTextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28161–28179 | 28137 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28181–28187 | 28137 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28190–28235 | 20900 | `EventMenuR2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28192–28197 | 28190 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28199–28206 | 28190 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28208–28226 | 28190 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28228–28234 | 28190 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28237–28284 | 20900 | `DemandMenuR` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28239–28246 | 28237 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28248–28255 | 28237 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28257–28275 | 28237 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28277–28283 | 28237 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28286–28334 | 20900 | `WitnessMenuR` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28288–28297 | 28286 | `TextBoxes` | 4 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28299–28305 | 28286 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28307–28325 | 28286 | `Buttons` | 7 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28327–28333 | 28286 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28336–28373 | 20900 | `WeaponMenuR` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28338–28343 | 28336 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28345–28363 | 28336 | `Buttons` | 7 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28365–28372 | 28336 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28375–28412 | 20900 | `SuspectMenuR` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28377–28382 | 28375 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28384–28402 | 28375 | `Buttons` | 7 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28404–28411 | 28375 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28414–28450 | 20900 | `HostageMenuR` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28416–28421 | 28414 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28423–28441 | 28414 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28443–28449 | 28414 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28452–28489 | 20900 | `LocationMenuR` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28454–28459 | 28452 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28461–28479 | 28452 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28481–28488 | 28452 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28491–28527 | 20900 | `FloorMenuR` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28493–28498 | 28491 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28499–28517 | 28491 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28519–28526 | 28491 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28529–28565 | 20900 | `FloorMenuR2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28531–28536 | 28529 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28537–28555 | 28529 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28557–28564 | 28529 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28567–28603 | 20900 | `FloorMenuR3` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28569–28574 | 28567 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28575–28593 | 28567 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28595–28602 | 28567 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28605–28642 | 20900 | `FloorMenuR4` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28607–28612 | 28605 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28614–28632 | 28605 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28634–28641 | 28605 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28644–28696 | 20900 | `AdvantageMenuR` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28646–28670 | 28644 | `Buttons` | 11 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28672–28678 | 28644 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28680–28686 | 28644 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28688–28695 | 28644 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28698–28736 | 20900 | `ObjectivesMenuR` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28700–28707 | 28698 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28709–28727 | 28698 | `Buttons` | 7 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28729–28735 | 28698 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28738–28775 | 20900 | `CrimeMenuMissionS` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28740–28745 | 28738 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28747–28765 | 28738 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28767–28774 | 28738 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28777–28828 | 20900 | `EventMenuS` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28779–28786 | 28777 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28788–28799 | 28777 | `ScrollTextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28801–28819 | 28777 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28821–28827 | 28777 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28830–28878 | 20900 | `EventMenuS2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28832–28838 | 28830 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28840–28849 | 28830 | `ScrollTextBoxes` | 4 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28851–28869 | 28830 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28871–28877 | 28830 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28880–28935 | 20900 | `DemandMenuS` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28882–28893 | 28880 | `TextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28895–28906 | 28880 | `ScrollTextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28908–28926 | 28880 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28928–28934 | 28880 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28937–28988 | 20900 | `WitnessMenuS` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28939–28950 | 28937 | `TextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28952–28959 | 28937 | `ScrollTextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28961–28979 | 28937 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28981–28987 | 28937 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28990–29029 | 20900 | `WeaponMenuS` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 28992–28998 | 28990 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29000–29018 | 28990 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29020–29028 | 28990 | `Sprites` | 4 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29031–29068 | 20900 | `SuspectMenuS` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29033–29038 | 29031 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29040–29058 | 29031 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29060–29067 | 29031 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29070–29107 | 20900 | `SuspectMenuS2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29072–29077 | 29070 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29079–29097 | 29070 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29099–29106 | 29070 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29109–29148 | 20900 | `HostageMenuS` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29111–29117 | 29109 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29119–29137 | 29109 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29139–29147 | 29109 | `Sprites` | 4 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29150–29187 | 20900 | `LocationMenuS` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29152–29157 | 29150 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29159–29177 | 29150 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29179–29186 | 29150 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29189–29226 | 20900 | `FloorMenuS` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29191–29196 | 29189 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29198–29216 | 29189 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29218–29225 | 29189 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29228–29265 | 20900 | `FloorMenuS2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29230–29235 | 29228 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29237–29255 | 29228 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29257–29264 | 29228 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29267–29304 | 20900 | `FloorMenuS3` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29269–29274 | 29267 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29276–29294 | 29267 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29296–29303 | 29267 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29306–29343 | 20900 | `FloorMenuS4` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29308–29313 | 29306 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29315–29333 | 29306 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29335–29342 | 29306 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29345–29396 | 20900 | `AdvantageMenuS` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29347–29371 | 29345 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29373–29379 | 29345 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29381–29386 | 29345 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29388–29395 | 29345 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29398–29439 | 20900 | `ObjectivesMenuS` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29400–29410 | 29398 | `TextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29412–29430 | 29398 | `Buttons` | 8 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29432–29438 | 29398 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29441–29478 | 20900 | `CrimeMenuMissionX` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29443–29448 | 29441 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29450–29468 | 29441 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29470–29477 | 29441 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29480–29531 | 20900 | `EventMenuX` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29482–29489 | 29480 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29491–29502 | 29480 | `ScrollTextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29504–29522 | 29480 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29524–29530 | 29480 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29533–29584 | 20900 | `DemandMenuX` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29535–29544 | 29533 | `TextBoxes` | 4 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29546–29555 | 29533 | `ScrollTextBoxes` | 4 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29557–29575 | 29533 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29577–29583 | 29533 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29586–29637 | 20900 | `WitnessMenuX` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29588–29599 | 29586 | `TextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29601–29608 | 29586 | `ScrollTextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29610–29628 | 29586 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29630–29636 | 29586 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29639–29675 | 20900 | `WeaponMenuX` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29641–29646 | 29639 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29648–29666 | 29639 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29668–29674 | 29639 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29677–29714 | 20900 | `SuspectMenuX` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29679–29684 | 29677 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29686–29704 | 29677 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29706–29713 | 29677 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29716–29756 | 20900 | `HostageMenuX` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29718–29725 | 29716 | `ScrollTextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29727–29745 | 29716 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29747–29755 | 29716 | `Sprites` | 4 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29758–29795 | 20900 | `LocationMenuX` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29760–29765 | 29758 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29767–29785 | 29758 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29787–29794 | 29758 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29797–29834 | 20900 | `FloorMenuX` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29799–29804 | 29797 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29806–29824 | 29797 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29826–29833 | 29797 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29836–29873 | 20900 | `FloorMenuX2` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29838–29843 | 29836 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29845–29863 | 29836 | `Buttons` | 10 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29865–29872 | 29836 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29875–29927 | 20900 | `AdvantageMenuX` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29877–29901 | 29875 | `Buttons` | 13 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29903–29909 | 29875 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29911–29917 | 29875 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29919–29926 | 29875 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29929–29968 | 20900 | `ObjectivesMenuX` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29931–29939 | 29929 | `TextBoxes` | 4 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29941–29959 | 29929 | `Buttons` | 9 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29961–29967 | 29929 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29970–30007 | 20900 | `CrimeMenuMissionY` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29972–29977 | 29970 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29979–29997 | 29970 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 29999–30006 | 29970 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30009–30054 | 20900 | `EventMenuY` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30011–30016 | 30009 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30018–30025 | 30009 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30027–30045 | 30009 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30047–30053 | 30009 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30056–30111 | 20900 | `DemandMenuY` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30058–30069 | 30056 | `TextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30071–30082 | 30056 | `ScrollTextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30084–30102 | 30056 | `Buttons` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30104–30110 | 30056 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30113–30164 | 20900 | `WitnessMenuY` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30115–30126 | 30113 | `TextBoxes` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30128–30135 | 30113 | `ScrollTextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30137–30155 | 30113 | `Buttons` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30157–30163 | 30113 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30166–30205 | 20900 | `WeaponMenuY` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30168–30174 | 30166 | `TextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30176–30194 | 30166 | `Buttons` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30196–30204 | 30166 | `Sprites` | 4 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30207–30244 | 20900 | `SuspectMenuY` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30209–30214 | 30207 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30216–30234 | 30207 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30236–30243 | 30207 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30246–30285 | 20900 | `HostageMenuY` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30248–30254 | 30246 | `ScrollTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30256–30274 | 30246 | `Buttons` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30276–30284 | 30246 | `Sprites` | 4 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30287–30324 | 20900 | `LocationMenuY` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30289–30294 | 30287 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30296–30314 | 30287 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30316–30323 | 30287 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30326–30355 | 20900 | `FloorMenuY` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30328–30346 | 30326 | `Buttons` | 6 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30348–30354 | 30326 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30357–30408 | 20900 | `AdvantageMenuY` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30359–30383 | 30357 | `Buttons` | 7 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30385–30391 | 30357 | `VariableTextBoxes` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30393–30398 | 30357 | `TextBoxes` | 1 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30400–30407 | 30357 | `Sprites` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30410–30448 | 20900 | `ObjectivesMenuY` | 0 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30412–30419 | 30410 | `TextBoxes` | 3 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30421–30439 | 30410 | `Buttons` | 5 | L3/L6 | Open | Brief | D16/H7, H1, D9 |
| 30441–30447 | 30410 | `Sprites` | 2 | L3/L6 | Open | Brief | D16/H7, H1, D9 |

### `CareerWeapon`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 30456–31710 | 1 | `CareerWeapon` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30458–30599 | 30456 | `CareerWeaponMain` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30460–30463 | 30458 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30464–30479 | 30458 | `VariableSprites` | 10 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30481–30491 | 30458 | `VariableFrameSprites` | 6 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30493–30526 | 30458 | `VariableTextBoxes` | 21 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30528–30563 | 30458 | `TextBoxes` | 25 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30566–30573 | 30458 | `TransparentBoxes` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30575–30597 | 30458 | `Buttons` | 13 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30601–30614 | 30456 | `PreBriefBreifHi` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30603–30606 | 30601 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30608–30613 | 30601 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30616–30629 | 30456 | `PreBriefGearHi` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30618–30621 | 30616 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30623–30628 | 30616 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30631–30644 | 30456 | `PreBriefActiveHi` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30633–30636 | 30631 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30638–30643 | 30631 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30650–30716 | 30456 | `M4` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30652–30655 | 30650 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30657–30663 | 30650 | `TransparentBoxes` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30665–30671 | 30650 | `VariableTextBoxes` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30673–30683 | 30650 | `Sprites` | 6 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30685–30693 | 30650 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30695–30700 | 30650 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30702–30715 | 30650 | `Buttons` | 8 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30718–30737 | 30456 | `M4PL` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30720–30723 | 30718 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30724–30729 | 30718 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30731–30736 | 30718 | `Sprites` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30739–30758 | 30456 | `M4SL` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30741–30744 | 30739 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30745–30750 | 30739 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30752–30757 | 30739 | `Sprites` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30760–30818 | 30456 | `Benelli` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30762–30765 | 30760 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30767–30773 | 30760 | `VariableTextBoxes` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30775–30785 | 30760 | `Sprites` | 6 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30787–30795 | 30760 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30797–30802 | 30760 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30804–30817 | 30760 | `Buttons` | 8 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30820–30839 | 30456 | `BenPL` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30822–30825 | 30820 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30826–30831 | 30820 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30833–30838 | 30820 | `Sprites` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30841–30860 | 30456 | `BenSL` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30843–30846 | 30841 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30847–30852 | 30841 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30854–30859 | 30841 | `Sprites` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30862–30920 | 30456 | `MP5` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30864–30867 | 30862 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30869–30875 | 30862 | `VariableTextBoxes` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30877–30887 | 30862 | `Sprites` | 6 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30889–30897 | 30862 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30899–30904 | 30862 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30906–30919 | 30862 | `Buttons` | 8 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30922–30941 | 30456 | `MP-5PL` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30924–30927 | 30922 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30928–30933 | 30922 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30935–30940 | 30922 | `Sprites` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30943–30962 | 30456 | `MP-5SL` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30945–30948 | 30943 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30949–30954 | 30943 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30956–30961 | 30943 | `Sprites` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30964–31022 | 30456 | `MP5S` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30966–30969 | 30964 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30971–30977 | 30964 | `VariableTextBoxes` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30979–30989 | 30964 | `Sprites` | 6 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 30991–30999 | 30964 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31001–31006 | 30964 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31008–31021 | 30964 | `Buttons` | 8 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31024–31043 | 30456 | `MP-5SPL` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31026–31029 | 31024 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31030–31035 | 31024 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31037–31042 | 31024 | `Sprites` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31045–31064 | 30456 | `MP-5SSL` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31047–31050 | 31045 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31051–31056 | 31045 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31058–31063 | 31045 | `Sprites` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31069–31127 | 30456 | `1911` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31071–31074 | 31069 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31076–31082 | 31069 | `VariableTextBoxes` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31084–31094 | 31069 | `Sprites` | 6 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31096–31101 | 31069 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31103–31111 | 31069 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31112–31125 | 31069 | `Buttons` | 6 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31129–31148 | 30456 | `1911PL` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31131–31134 | 31129 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31135–31140 | 31129 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31142–31147 | 31129 | `Sprites` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31150–31169 | 30456 | `1911SL` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31152–31155 | 31150 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31156–31161 | 31150 | `TextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31163–31168 | 31150 | `Sprites` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31174–31214 | 30456 | `Toolkit` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31176–31179 | 31174 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31181–31188 | 31174 | `Buttons` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31190–31196 | 31174 | `Sprites` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31198–31203 | 31174 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31205–31213 | 31174 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31216–31256 | 30456 | `Handcuffs` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31218–31221 | 31216 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31223–31230 | 31216 | `Buttons` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31232–31238 | 31216 | `Sprites` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31240–31245 | 31216 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31247–31255 | 31216 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31258–31308 | 30456 | `CS` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31260–31263 | 31258 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31265–31274 | 31258 | `Buttons` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31276–31281 | 31258 | `VariableTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31283–31290 | 31258 | `Sprites` | 3 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31292–31297 | 31258 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31299–31307 | 31258 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31310–31360 | 30456 | `C2` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31312–31315 | 31310 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31317–31326 | 31310 | `Buttons` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31328–31333 | 31310 | `VariableTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31335–31342 | 31310 | `Sprites` | 3 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31344–31349 | 31310 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31351–31359 | 31310 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31362–31412 | 30456 | `Flashbang` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31364–31367 | 31362 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31369–31378 | 31362 | `Buttons` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31380–31385 | 31362 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31387–31392 | 31362 | `VariableTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31394–31401 | 31362 | `Sprites` | 3 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31403–31411 | 31362 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31414–31454 | 30456 | `Chemlight` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31416–31419 | 31414 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31421–31428 | 31414 | `Buttons` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31430–31436 | 31414 | `Sprites` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31438–31443 | 31414 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31445–31453 | 31414 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31456–31496 | 30456 | `Optiwand` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31458–31461 | 31456 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31463–31470 | 31456 | `Buttons` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31472–31478 | 31456 | `Sprites` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31480–31485 | 31456 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31487–31495 | 31456 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31500–31540 | 30456 | `Shoes` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31502–31505 | 31500 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31507–31514 | 31500 | `Buttons` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31516–31522 | 31500 | `Sprites` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31524–31529 | 31500 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31531–31539 | 31500 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31542–31582 | 30456 | `Helmet` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31544–31547 | 31542 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31549–31556 | 31542 | `Buttons` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31558–31564 | 31542 | `Sprites` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31566–31571 | 31542 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31573–31581 | 31542 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31584–31624 | 30456 | `Holster` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31586–31589 | 31584 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31591–31598 | 31584 | `Buttons` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31600–31606 | 31584 | `Sprites` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31608–31613 | 31584 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31615–31623 | 31584 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31626–31666 | 30456 | `Vest` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31628–31631 | 31626 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31633–31640 | 31626 | `Buttons` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31642–31648 | 31626 | `Sprites` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31650–31655 | 31626 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31657–31665 | 31626 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31668–31708 | 30456 | `Belacalava` | 0 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31670–31673 | 31668 | `Background` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31675–31682 | 31668 | `Buttons` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31684–31690 | 31668 | `Sprites` | 2 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31692–31697 | 31668 | `ScrollTextBoxes` | 1 | L3/L6 | Open | Kit | D16/H7, D1/D3 |
| 31699–31707 | 31668 | `TextBoxes` | 4 | L3/L6 | Open | Kit | D16/H7, D1/D3 |

### `CareerWon`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 31718–31813 | 1 | `CareerWon` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 31720–31812 | 31718 | `CareerWonMain` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 31722–31725 | 31720 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 31727–31759 | 31720 | `VariableTextBoxes` | 22 | L3/L6 | Open | Career | D16/H7, D8 |
| 31761–31785 | 31720 | `TextBoxes` | 16 | L3/L6 | Open | Career | D16/H7, D8 |
| 31787–31803 | 31720 | `VariableFrameSprites` | 10 | L3/L6 | Open | Career | D16/H7, D8 |
| 31805–31811 | 31720 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |

### `CareerLost`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 31815–31911 | 1 | `CareerLost` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 31817–31910 | 31815 | `CareerLostMain` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 31819–31822 | 31817 | `Background` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 31824–31857 | 31817 | `VariableTextBoxes` | 22 | L3/L6 | Open | Career | D16/H7, D8 |
| 31859–31883 | 31817 | `TextBoxes` | 16 | L3/L6 | Open | Career | D16/H7, D8 |
| 31885–31901 | 31817 | `VariableFrameSprites` | 10 | L3/L6 | Open | Career | D16/H7, D8 |
| 31903–31909 | 31817 | `Buttons` | 1 | L3/L6 | Open | Career | D16/H7, D8 |

### `CareerDead`

| Lines | Parent | Block | Direct records | Phase | Status | Test | PAR |
|---|---:|---|---:|---|---|---|---|
| 31913–32009 | 1 | `CareerDead` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 31915–32008 | 31913 | `CareerDeadMain` | 0 | L3/L6 | Open | Career | D16/H7, D8 |
| 31917–31920 | 31915 | `BackGround` | 1 | L3/L6 | Open | Career | D16/H7, D8 |
| 31922–31954 | 31915 | `VariableTextBoxes` | 22 | L3/L6 | Open | Career | D16/H7, D8 |
| 31956–31980 | 31915 | `TextBoxes` | 16 | L3/L6 | Open | Career | D16/H7, D8 |
| 31982–31998 | 31915 | `VariableFrameSprites` | 10 | L3/L6 | Open | Career | D16/H7, D8 |
| 32000–32007 | 31915 | `Buttons` | 2 | L3/L6 | Open | Career | D16/H7, D8 |
