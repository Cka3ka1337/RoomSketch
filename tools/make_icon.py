# EZRoom icon (same drawing as the SteamVR dashboard thumbnail, default green accent) -> res/ezroom.ico
from PIL import Image, ImageDraw
S = 1024; k = S / 128
im = Image.new('RGBA', (S, S), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
d.rounded_rectangle([4*k, 4*k, 124*k, 124*k], radius=24*k, fill=(31, 31, 31, 255))
g = (127, 187, 6, 255); w = int(8*k)
d.rounded_rectangle([28*k, 34*k, 100*k, 94*k], radius=6*k, outline=g, width=w)
d.line([64*k, 50*k, 64*k, 78*k], fill=g, width=w); d.line([50*k, 64*k, 78*k, 64*k], fill=g, width=w)
im.save('res/ezroom.ico', sizes=[(16, 16), (20, 20), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
