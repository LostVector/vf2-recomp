# Source after the stock VF2 environment, with presentation set by the caller.
export VF2_ATLAS_SNAPSHOT_DECODE=1
case "$presentation" in
    60) export VF2_SWAP_INTERVAL=1 ;;
    57.52) export VF2_SWAP_INTERVAL=0 ;;
    *) return 64 ;;
esac
