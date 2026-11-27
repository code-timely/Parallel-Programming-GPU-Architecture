#!/usr/bin/env bash
# Benchmark sweep for Producer-Consumer semaphore implementations

REPS=${1:-5}
OUT=${2:-results.csv}
PROGS=${PROGS:-"p1v p2v p3v p4v"}

# The three testcases for Array Size (N)
NS=("100" "10000" "1000000")

# The total number of items to produce/consume across all threads.
# We keep this constant (1e7) so n * P is always the same.
# 10,000,000 is perfectly divisible by 1, 2, 4, 8, 16, 32, 64.
TOTAL_PRODS=10000000 

# Fetch cores safely across Linux and macOS
CORES=$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)

# Sweep P: powers of 2 up to CORES
if [ -z "$PS" ]; then
  max=$CORES
  PS=""; p=1
  while [ $p -le $max ]; do PS="$PS $p"; p=$((p*2)); done
  
  # Ensure max cores is in the sweep if it wasn't a perfect power of 2
  case " $PS " in *" $max "*) ;; *) PS="$PS $max";; esac
fi

echo "prog,N,P,n,median_s,min_s,max_s" > "$OUT"
echo "Hardware Cores: $CORES | P sweep: $PS | Repetitions: $REPS"
echo "Total Workload (n * P): $TOTAL_PRODS items"
echo "Results will be saved to: $OUT"
echo "---------------------------------------------------------"

for N in "${NS[@]}"; do
  for P in $PS; do 
    
    # Calculate n so that total workload (n * P) remains constant!
    n=$(( TOTAL_PRODS / P ))
    
    for prog in $PROGS; do
      
      if [ ! -x "./$prog" ]; then
        echo "Error: Executable ./$prog not found. Run 'make' first."
        continue
      fi

      # Print progress to the terminal (without a newline)
      printf "Benchmarking %-4s | N=%-7d P=%-3d n=%-7d ... " "$prog" "$N" "$P" "$n"
      
      times=""
      for r in $(seq $REPS); do
        # Execute program. Redirect stdout to /dev/null, capture stderr time.
        t=$(./$prog "$N" "$P" "$n" 2>&1 >/dev/null | awk '/Execution time/ {print $4}')
        
        if [ -n "$t" ]; then
          times="$times $t"
        fi
      done
      
      if [ -z "$times" ]; then 
        echo "FAILED (No time captured)"
        echo "$prog,$N,$P,$n,NA,NA,NA" >> "$OUT"
      else
        # Sort times and calculate min, max, and median mathematically
        calc=$(printf "%s\n" $times | sort -g | awk '
          {a[NR]=$1}
          END {
            m = (NR % 2) ? a[(NR + 1) / 2] : (a[NR / 2] + a[NR / 2 + 1]) / 2;
            printf "%.6f,%.6f,%.6f", m, a[1], a[NR]
          }')
        
        echo "$prog,$N,$P,$n,$calc" >> "$OUT"
        median_val=$(echo "$calc" | cut -d, -f1)
        echo "Done (Median: ${median_val}s)"
      fi
      
    done 
  done 
done

echo "---------------------------------------------------------"
echo "Benchmarking complete. See $OUT for full results."