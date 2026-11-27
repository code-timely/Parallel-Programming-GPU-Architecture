import os
import random

# Configuration
TEST_DIR = "tests"
MAX_VERTICES = 10000  # Matches the max_vertices in the C code

# Three different total number of operations
OP_COUNTS = [100000, 500000, 1000000]

# Three different operation ratios: (Insert%, Delete%, Search%)
RATIOS = {
    "80_10_10": (0.80, 0.10, 0.10),
    "30_30_40": (0.30, 0.30, 0.40),
    "10_10_80": (0.10, 0.10, 0.80)
}

# Opcodes mapping expected by the C code
# 0: Insert, 1: Delete, 2: Search
OPCODES = [0, 1, 2]

def generate_operations(filepath, num_ops, weights):
    print(f"Generating {filepath} ({num_ops} operations)...")
    
    # Pre-generate the uniform mix of operations based on the exact probability weights
    ops_sequence = random.choices(OPCODES, weights=weights, k=num_ops)
    
    with open(filepath, 'w') as f:
        for op in ops_sequence:
            u = random.randint(0, MAX_VERTICES - 1)
            v = random.randint(0, MAX_VERTICES - 1)
            
            # Ensure distinct vertices (u != v) for the edge
            while u == v:
                v = random.randint(0, MAX_VERTICES - 1)
                
            f.write(f"{op} {u} {v}\n")

def main():
    if not os.path.exists(TEST_DIR):
        os.makedirs(TEST_DIR)

    for ratio_name, weights in RATIOS.items():
        for count in OP_COUNTS:
            filename = f"ops_{ratio_name}_{count}.txt"
            filepath = os.path.join(TEST_DIR, filename)
            generate_operations(filepath, count, weights)
            
    print("\nAll test cases generated successfully in the 'tests' directory!")

if __name__ == "__main__":
    main()