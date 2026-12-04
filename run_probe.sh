#!/bin/sh
# Zero-shot Doom level probe driver: runs the two prompt samples
# sequentially on the U4 pack, greedy, gen cap 90 tokens each.
# Each sample is retried up to 3 times if the engine dies without
# producing generated text (this bench's runtime has killed detached
# engine processes before; see the exploration memo, section 3).
# Detached-safe: all output lands in runs/.
cd /home/hatch/workspace/nanotensor/doom-lab || exit 1
BIN=/home/hatch/workspace/nanotensor/glimmer-engine-run/nq2_glimmer_infer
CKPT=/home/hatch/workspace/nanotensor/glimmer/Muse-Glimmer-30B
PACK=/home/hatch/workspace/nanotensor/glimmer-packs/glimmer30b-u4.nq2

for n in 1 2; do
  attempt=1
  while [ $attempt -le 3 ]; do
    echo "=== sample $n attempt $attempt start $(date -Is) ===" >> runs/driver.log
    stdbuf -oL -eL "$BIN" --ckpt "$CKPT" --pack "$PACK" \
        --gen 90 --threads 4 run "$(cat prompt$n.txt)" \
        > runs/sample$n.log 2> runs/sample$n.err
    echo "=== sample $n attempt $attempt exit=$? end $(date -Is) ===" >> runs/driver.log
    if grep -q "generated text" runs/sample$n.log; then break; fi
    attempt=$((attempt + 1))
  done
  touch runs/sample$n.done
done
touch runs/all.done
echo "=== all done $(date -Is) ===" >> runs/driver.log
