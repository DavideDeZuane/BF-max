
## Simulations


To track the amount of time required to compelete a specific utility and use `nfty.sh` for reporting when done use the following use the following command:

```
nohup bash -c '
START=$(date +%s)
<COMMAND>
END=$(date +%s)
ELAPSED=$((END - START))
TIME_FMT=$(printf "%02dh:%02dm:%02ds" $((ELAPSED/3600)) $((ELAPSED%3600/60)) $((ELAPSED%60)))
curl -d "OOP(3) Constant time done in ${TIME_FMT}" https://ntfy.sh/bike-bfmax
' &
```

