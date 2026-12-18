#!/usr/bin/python
#This file is used by bldc project to modify iar project file(*.ewp) according to the 'make xconfig' result
#miaofng@2010 initial version
#

import os, sys
from lxml import etree

top_dir = os.getcwd()

def path_win(path):
	ret = "";
	size = len(path)
	for i in range(size):
		if (path[i] != '/'):
			ret = ret + path[i];
		else:
			ret = ret + '\\';
	return ret;

def file_search_by_name_recursive(fname, root_dir):
	#search a file inside the folder and all the sub folder
	found = None
	for root, dirs, files in os.walk(root_dir):
		if fname in files:
			found = os.path.join(root, fname)
			break
		else:
			for dir in dirs:
				root_dir = os.path.join(root, dir)
				found = file_search_by_name_recursive(fname, root_dir)
				if found:
					break
	return found

def file_enum_by_ext(root_dir, ext_list = [".h", ".H"]):
	#print("file_enum_by_ext(%s)" % root_dir)
	path_list = []
	for fname in os.listdir(root_dir):
		ext = os.path.splitext(fname)[-1]
		if ext in ext_list:
			fpath = os.path.join(root_dir, fname)
			fpath = os.path.relpath(fpath, top_dir)
			path_list.append(fpath)

	#print(path_list)
	return path_list

def lib_check(item):
	_, ext = os.path.splitext(item)
	return ext.upper() in [".LIB"]
def obj_check(item):
	_, ext = os.path.splitext(item)
	return ext.upper() in [".O"]
def dir_check(item):
	return os.path.basename(item) == ""

def src_search(obj_path):
	"""
	search .c or .s according to the path of .o
	note: obj_path is rel path to top_dir
	"""
	ext_list = [".c", ".C", ".s", ".S"]
	src_path = None
	for ext in ext_list:
		path_to_test = os.path.join(top_dir, obj_path.replace(".o", ext))
		#print("path_to_test = %s" % path_to_test)
		if os.path.exists(path_to_test):
			src_path = os.path.relpath(path_to_test, top_dir)
			break
	#print("obj_path = %s" % obj_path)
	#print("src_path = %s" % src_path)
	return src_path

