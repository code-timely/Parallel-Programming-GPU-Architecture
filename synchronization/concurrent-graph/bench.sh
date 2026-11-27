#!/usr/bin/env bash
# Benchmark sweep for Graph Operations (P1 to P6)
# usage: ./bench_graph.sh [reps=5] [csv=graph_results.csv]

REPS=${1:-5}
OUT=${2:-graph_results.csv}
TMO=${TMO:-300}
PROGS=${PROGS:-"p1 p2 p3 p4 p5 p6"}

# Ratios and Operation Counts mapped to your existing test files
RATIOS=("80_10_10" "30_30_40" "10_10_80")
OP_COUNTS=("100000" "500000" "1000000")
TEST_DIR="tests"

CORES=$(nproc)

# Thread sweep: powers of 2 up to the total number of cores
if [ -z "$THREADS" ]; then
  max=$CORES
  THREADS=""; t=1
  while [ $t -le $max ]; do THREADS="$THREADS $t"; t=$((t*2)); done
  case " $THREADS " in *" $max "*) ;; *) THREADS="$THREADS $max";; esac
fi

echo "prog,ratio,num_ops,threads,median_s,min_s,max_s" > "$OUT"
echo "cores=$CORES  Thread sweep:$THREADS  reps=$REPS"
echo "Reading test files from ./$TEST_DIR/ ..."

for ratio in "${RATIOS[@]}"; do
  for ops in "${OP_COUNTS[@]}"; do
    
    file="${TEST_DIR}/ops_${ratio}_${ops}.txt"
    if [ ! -f "$file" ]; then
      echo "Warning: Test file $file not found. Skipping..."
      continue
    fi

    for threads in $THREADS; do
      for prog in $PROGS; do
        if [ ! -x "./$prog" ]; then
            echo "Warning: Executable ./$prog not found. Skipping..."
            continue
        fi

        times=""
        for r in $(seq $REPS); do
          # Extract execution time from the C program's output
          t=$(timeout "$TMO" ./$prog "$file" "$ops" "$threads" | awk '/Execution Time/{print $(NF-1)}')
          [ -n "$t" ] && times="$times $t"
        done
        
        if [ -z "$times" ]; then 
          line="$prog,$ratio,$ops,$threads,NA,NA,NA"
        else
          # Sort the times to calculate min, median, and max
          sorted=$(printf "%s\n" $times | sort -g)
          line=$(echo "$sorted" | awk -v prog=$prog -v ratio=$ratio -v ops=$ops -v th=$threads '{a[NR]=$1}
            END{m=(NR%2)?a[(NR+1)/2]:(a[NR/2]+a[NR/2+1])/2; printf "%s,%s,%s,%s,%.6f,%.6f,%.6f", prog,ratio,ops,th,m,a[1],a[NR]}')
        fi
        echo "$line" | tee -a "$OUT"
      done
    done
  done
done

echo "Benchmarking complete. Results saved to $OUT"