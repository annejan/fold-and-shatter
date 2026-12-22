# compare.sh VIDEO T...: the badge code's picture above, the first version's below
v=$1; shift; rm -rf cmp; mkdir cmp; i=0
./take 30 cmp/o.raw || exit 1
for t in "$@"; do ffmpeg -y -loglevel error -f rawvideo -pix_fmt rgb565le -s 400x240 -r 30 -ss $t -i cmp/o.raw -frames:v 1 cmp/a.png; ffmpeg -y -loglevel error -ss $t -i "$v" -frames:v 1 -vf scale=400:240 cmp/b.png; ffmpeg -y -loglevel error -i cmp/a.png -i cmp/b.png -filter_complex vstack cmp/$(printf %02d $i).png; i=$((i+1)); done
ffmpeg -y -loglevel error -i cmp/%02d.png -vf tile=4x$(((i+3)/4)):padding=6 -frames:v 1 cmp.png
