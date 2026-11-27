PROGS=${@:-p1 p2 p3 p4}
CONFIGS=("1 2 200" "4 3 300" "16 4 500" "7 2 1000" "64 3 2000")
TMO=${TMO:-120}
fail=0
for prog in $PROGS; do
  for cfg in "${CONFIGS[@]}"; do
    set -- $cfg; N=$1; P=$2; n=$3
    exp=$(awk -v t=$((P*n)) 'BEGIN{for(i=0;i<t;i++) printf "%d ", i; printf "\n"}')
    got=$(timeout "$TMO" ./$prog $N $P $n 2>/dev/null)
    if [ "$got" == "$exp" ]; then echo "PASS $prog N=$N P=$P n=$n"
    else echo "FAIL $prog N=$N P=$P n=$n"; fail=1; fi
  done
done
exit $fail
