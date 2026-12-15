#!/bin/sh
# supervisor/ballast-eff.sh: the effect helper ballastd spawns (SCHED_OTHER prio 10; QNX sh; run as root).
# Each op prints key=value lines; exit 0 = the operation succeeded as observed.
#   check PKG PREV     pkg_sha256 of the package file, prev_image of the running previous container
#   import REF         the image REF is present (qcmctl image list); this build does not re-import
#   stage JSON NAME    qcmctl container create -I JSON
#   start NAME         qcmctl container start NAME; pid and the ip of pod NAME-pod read back
#   stop NAME          qcmctl container stop -T 1 NAME (graceful; ballastd escalates with kill())
#   pid NAME           pid and ip of NAME (recovery after a restart)
export PATH=/proc/boot:/system/bin:/system/xbin:/bin:/usr/bin:/sbin:/usr/sbin:${PATH:-}
op="$1"; a1="$2"; a2="$3"
pidof() { qcmctl container status -O json "$1" 2>/dev/null | tr ',' '\n' | sed -n 's/.*"com.qnx.containers.container.status.pid": *"\{0,1\}\([0-9]*\).*/\1/p' | head -1; }
podip() { qcmctl pod status -O json "$1-pod" 2>/dev/null | sed -n 's/.*"network":{"ip":"\([0-9.]*\)".*/\1/p' | head -1; }  # pod name: <container>-pod
case "$op" in
  check)
    s="$(openssl dgst -sha256 "$a1" 2>/dev/null | sed 's/.*= //')"; echo "pkg_sha256=${s:-NONE}"
    img="$(qcmctl container status -O json "$a2" 2>/dev/null | tr ',' '\n' | sed -n 's/.*"image": *"\([^"]*\)".*/\1/p' | head -1)"
    st="$(qcmctl container status "$a2" 2>/dev/null | awk '$1=="State"{print $2}')"
    [ "$st" = Running ] || img="NOT_RUNNING:$st"
    echo "prev_image=$img"; [ -n "$s" ] ;;
  import) qcmctl image list | awk 'NR>1{print $1":"$2}' | grep -qx "$a1" && echo "present=1" ;;
  stage) id="$(qcmctl container create -I "$a1" 2>&1)"; echo "id=$id"; echo "$id" | grep -qE '^[0-9a-f]{64}$' ;;
  start) qcmctl container start "$a1" || exit 1
         st="$(qcmctl container status "$a1" | awk '$1=="State"{print $2}')"; echo "state=$st"
         ip="$(podip "$a1")"; echo "pid=$(pidof "$a1")"; echo "ip=$ip"
         # /health readback (worker period precondition), bounded: up to 20 x 0.1 s for the listener
         i=0; h=""; while [ $i -lt 20 ]; do h="$(curl -s -m 1 "http://$ip:18080/health")" && [ -n "$h" ] && break; sleep 0.1; i=$((i+1)); done
         echo "health_period=$(echo "$h" | sed -n 's/.*"period_us":\([0-9]*\).*/\1/p')"
         [ "$st" = Running ] ;;
  stop) qcmctl container stop -T 1 "$a1"; rc=$?; echo "stop_rc=$rc"; exit $rc ;;
  pid) i=0; while [ $i -lt 30 ]; do st="$(qcmctl container status "$a1" 2>/dev/null | awk '$1=="State"{print $2}')"
         [ "$st" = Running ] || [ -z "$st" ] && break; sleep 0.1; i=$((i+1)); done   # a start still in flight: wait (<= 3 s)
       echo "state=${st:-absent}"; echo "pid=$(pidof "$a1")"; echo "ip=$(podip "$a1")" ;;
  *) echo "usage"; exit 2 ;;
esac
