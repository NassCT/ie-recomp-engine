# grid.py OUT RUN NAMES..: a over b, one column a name
import sys; from PIL import Image
o,d,*n=sys.argv[1:]; I=[[Image.open(f'{d}/{g}/shots/{x}.bmp').convert('RGB') for x in n] for g in 'ab']; w,h=I[0][0].size
im=Image.new('RGB',((w+6)*len(n),(h+6)*2),(255,0,255))
for r in range(2):
  for c in range(len(n)): im.paste(I[r][c],(c*(w+6),r*(h+6)))
im.save(o)
