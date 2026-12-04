#!/bin/bash
# runs the super fits one after another (each uses all 8 cores); waits for the EVH refit first
cd ~/LEPP/tests/tools
until grep -q "held-out" ~/LEPP/data/super/evh5150b_fit.log; do sleep 30; done
for k in evhstealth deluxe rectifier jcm800 evh3lbx; do
  case $k in evh3lbx|evhstealth) n=900;; *) n=500;; esac
  python fit_super.py ~/LEPP/build/Release ~/LEPP/data/super/${k}_spec.json ~/LEPP/data/super/${k}_super.json $n > ~/LEPP/data/super/${k}_fit.log 2>&1
  echo "$(date +%H:%M) $k $(grep held-out ~/LEPP/data/super/${k}_fit.log)" >> ~/LEPP/data/super/queue.log
done
echo "$(date +%H:%M) ALL DONE" >> ~/LEPP/data/super/queue.log
