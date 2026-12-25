# shot.py OUT DIR NAME: the two games' BMP side by side
import sys; from PIL import Image
o,d,n=sys.argv[1:4]; a=[Image.open(f'{d}/{g}/shots/{n}.bmp').convert('RGB') for g in 'ab']
w=sum(i.width for i in a)+12; im=Image.new('RGB',(w,max(i.height for i in a)),(40,40,40)); im.paste(a[0],(0,0)); im.paste(a[1],(a[0].width+12,0)); im.save(o)
