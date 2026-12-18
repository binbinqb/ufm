#! /usr/bin/python
# -*- coding: utf-8 -*-

import vlc
import sys
from os.path import basename, expanduser, isfile, join as joined
#from pathlib import Path
import time
import settings

class Player:
	_stopped  = None

	def __init__(self, options = []):
		""" options for sout :=
		[':sout=#std{access=udp,mux=ts,dst=255.255.255.255:1234}:sout-keep']
		[':sout=#rtp{sdp=rtsp://:8554/stream} :no-sout-all :sout-keep']
		"""
		self.options = options
		if isinstance(options, str): self.options = [options]
		args = []
		args.append('')
		args.append('--no-xlib')
		args.append('--network-caching=%d' % settings.network_caching)
		self._Instance = vlc.Instance(args)
		self._player = self._Instance.media_player_new()

	def mute(self, m = True):
		"""
		Mute/Unmute audio.
		audio un/mute may be unreliable, see vlc.py docs.
		"""
		self._player.audio_set_mute(m)

	def volume(self, vol = 0.1):
		""" range: 0-1.0
		.audio_set_volume returns 0 if success, -1 otherwise,
		e.g. if the player is stopped or doesn't have media
		"""
		vol = int(vol * 100)
		if self._player and not self._stopped:
			return self._player.audio_set_volume(vol)

	def stop(self):
		"""Stop the player, resets media.
		"""
		if self._player:
			self._player.stop()
			self._stopped = True

	def play(self, location = ""):
		"""success return 0"""
		self.stop()
		#assert isfile(location) == True
		m = self._Instance.media_new(location)
		for option in self.options: m.add_option(option)
		self._player.set_media(m)
		if self._player.get_media():
			assert self._player.play() == 0
			self._stopped = False

	def pause(self, do_pause = 1):
		self._player.set_pause(do_pause)

def player_mainloop(url):
	print "play(url = %s)" % url
	player = Player()
	player.play(url)
	while True: time.sleep(1.0)

if __name__ == "__main__":
	from multiprocessing import Process	

	url = "udp://@:6000"
	if settings.config_use_rtp: url = "rtp://@:6000"
	print("player: url = %s" % url)

	while True:
		p = Process(target = player_mainloop, args=(url,) )
		p.start()
		p.join()
		print("vlc died:(((((((((((((((((((((((((((((, restart it ... ")
		time.sleep(0.1)

	"""
	time.sleep(3.0)
	while player._player.is_playing():
		time.sleep(1.0)
		print("%7.3f S" % (player._player.get_time() * 1e-3))
	"""
