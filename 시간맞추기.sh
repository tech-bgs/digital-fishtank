#!/bin/zsh
# 어항 보드에 맥의 현재 시각을 보내요. 밤 11시~아침 7시엔 물고기가 어두운 화면에서 자요.
# 어항 보드를 맥에 꽂은 뒤 실행 → ./시간맞추기.sh
# 보드는 전원이 켜져 있는 동안 시간을 기억해요. 전원이 끊기면 다시 실행해 주세요.
# (스틱이 같이 꽂혀 있어도 괜찮아요. 스틱은 이 신호를 무시해요.)
setopt nullglob
ports=(/dev/cu.usbmodem*)
if (( ${#ports} == 0 )); then echo "보드가 연결돼 있지 않아요."; exit 1; fi
now=$(date +%s)
for p in $ports; do
  printf "T%s\n" "$now" > "$p" 2>/dev/null && echo "보냄: $p"
done
echo "시간 $(date '+%H:%M') 을 보냈어요."
