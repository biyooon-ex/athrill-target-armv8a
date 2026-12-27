"""Devicetree blobs and their overlays, as a Raspberry Pi's firmware applies them.

The formats: the Devicetree Specification 0.4, chapter 5; overlays as the
Devicetree compiler makes them (__fixups__, __local_fixups__, __symbols__); the
parameters (__overrides__) as Raspberry Pi's documentation of overlays describes them.

Copyright 2026 Hakoniwa Laboratory
SPDX-License-Identifier: MIT
"""
import re
import struct

MAGIC = 0xD00DFEED
BEGIN_NODE, END_NODE, PROP, NOP, END = 1, 2, 3, 4, 9
SPECIAL = ("__symbols__", "__overrides__", "__fixups__", "__local_fixups__")
FALSE_WORDS = ("n", "no", "off", "false", "0")
TRUE_WORDS = ("y", "yes", "on", "true", "")
PULLS = {"off": 0, "down": 1, "up": 2}		# of a pin


class DevicetreeError(Exception):
    pass


class Node:
    def __init__(self, name=""):
        self.name = name
        self.properties = {}
        self.children = []

    def child(self, name):
        """By the whole name, or without the address if only one has the name"""
        for node in self.children:
            if node.name == name:
                return node
        found = [node for node in self.children if node.name.split("@")[0] == name]
        return found[0] if len(found) == 1 else None

    def make_child(self, name):
        node = self.child(name)
        if node is None:
            node = Node(name)
            self.children.append(node)
        return node

    def walk(self, path=""):
        yield path or "/", self
        for node in self.children:
            yield from node.walk(f"{path}/{node.name}")

    def cells(self, name):
        data = self.properties.get(name, b"")
        return list(struct.unpack(f">{len(data) // 4}I", data[:len(data) // 4 * 4]))

    def text(self, name):
        return self.properties.get(name, b"").split(b"\0")[0].decode("latin-1")

    def set_cells(self, name, *cells):
        self.properties[name] = struct.pack(f">{len(cells)}I", *cells)

    def set_text(self, name, text):
        self.properties[name] = text.encode() + b"\0"

    @property
    def phandle(self):
        return (self.cells("phandle") or self.cells("linux,phandle") or [0])[0]


class Devicetree:
    def __init__(self, data):
        try:
            self._parse(data)
        except (struct.error, IndexError, ValueError):
            raise DevicetreeError("not a Devicetree, or a damaged one") from None

    def _parse(self, data):
        magic, _, structure, strings, reserved, _, _, self.boot_cpu, _, _ = struct.unpack(">10I", data[:40])
        if magic != MAGIC:
            raise ValueError
        self.reserved = []
        while any(entry := struct.unpack_from(">QQ", data, reserved)):
            self.reserved.append(entry)
            reserved += 16
        self.root, stack, at = None, [], structure
        while True:
            token = struct.unpack_from(">I", data, at)[0]
            at += 4
            if token == BEGIN_NODE:
                end = data.index(b"\0", at)
                node = Node(data[at:end].decode("ascii"))
                at = (end + 4) & ~3
                if stack:
                    stack[-1].children.append(node)
                else:
                    self.root = node
                stack.append(node)
            elif token == END_NODE:
                stack.pop()
            elif token == PROP:
                size, name = struct.unpack_from(">II", data, at)
                name = data[strings + name:data.index(b"\0", strings + name)].decode("ascii")
                stack[-1].properties[name] = data[at + 8:at + 8 + size]
                at = (at + 8 + size + 3) & ~3
            elif token == END:
                break
            elif token != NOP:
                raise ValueError
        if self.root is None:
            raise ValueError
        self._find_references()

    def to_bytes(self):
        strings, places, structure = bytearray(), {}, bytearray()

        def pad():
            structure.extend(b"\0" * (-len(structure) % 4))

        def put(node):
            structure.extend(struct.pack(">I", BEGIN_NODE) + node.name.encode() + b"\0")
            pad()
            for name, value in node.properties.items():
                if name not in places:
                    places[name] = len(strings)
                    strings.extend(name.encode() + b"\0")
                structure.extend(struct.pack(">III", PROP, len(value), places[name]) + value)
                pad()
            for child in node.children:
                put(child)
            structure.extend(struct.pack(">I", END_NODE))

        put(self.root)
        structure.extend(struct.pack(">I", END))
        reserved = b"".join(struct.pack(">QQ", *entry) for entry in self.reserved + [(0, 0)])
        at = 40 + len(reserved)
        size = at + len(structure) + len(strings)
        head = struct.pack(">10I", MAGIC, size, at, at + len(structure), 40, 17, 16, self.boot_cpu, len(strings), len(structure))
        return head + reserved + bytes(structure) + bytes(strings)

    def node(self, path):
        """By the path or an alias; None when there is no such node"""
        if not path.startswith("/"):
            alias, _, rest = path.partition("/")
            aliases = self.root.child("aliases")
            path = (aliases.text(alias) if aliases else "") + ("/" + rest if rest else "")
            if not path:
                return None
        node = self.root
        for name in filter(None, path.split("/")):
            node = node.child(name)
            if node is None:
                return None
        return node

    def symbol(self, label):
        symbols = self.root.child("__symbols__")
        return symbols.text(label) if symbols else ""

    def by_phandle(self, phandle):
        for path, node in self.root.walk():
            if phandle and node.phandle == phandle:
                return path, node
        return None, None

    def highest_phandle(self):
        return max(node.phandle for _, node in self.root.walk())

    # Overlays

    def apply(self, overlay, parameters=()):
        """Applies the overlay, whose Devicetree is changed; the parameters are (name, value)."""
        overlay._move_phandles(self.highest_phandle())
        self._resolve(overlay)
        for name, value in parameters:
            overlay.set_parameter(name, value)
        waiting = [node for node in overlay.root.children if node.child("__overlay__")]
        overlay._change_phandles(self._phandles_kept(overlay, waiting))
        places = {}
        while waiting:
            later = []
            for fragment in waiting:
                path, target = self._target(fragment)
                if target is None:
                    later.append(fragment)
                    continue
                places[fragment.name] = path
                merge(target, fragment.child("__overlay__"))
            if len(later) == len(waiting):
                raise DevicetreeError(f"nothing in the Devicetree is what {later[0].name} is for")
            waiting = later			# they are for what another one has added
        self._take_symbols(overlay, places)

    def _target(self, fragment):
        if "target-path" in fragment.properties:
            path = fragment.text("target-path")
            return path, self.node(path)
        return self.by_phandle((fragment.cells("target") or [0])[0])

    def _find_references(self):
        """What an overlay says about itself: (node, property, offset) where a phandle of its own is"""
        self.references = []
        fixups = self.root.child("__local_fixups__")
        for path, node in fixups.walk() if fixups else ():
            for name in node.properties:
                self.references += [(self.node(path), name, at) for at in node.cells(name)]

    def _phandles_kept(self, overlay, fragments):
        """A node that has a phandle keeps it. {the one that the overlay has for the node: the node's}"""
        kept = {}

        def compare(target, source):
            if target.phandle and source.phandle:
                kept[source.phandle] = target.phandle
            for child in source.children:
                same = target.child(child.name)
                if same is not None:
                    compare(same, child)

        for fragment in fragments:
            target = self._target(fragment)[1] or overlay._target(fragment)[1]
            if target is not None:
                compare(target, fragment.child("__overlay__"))
        return kept

    def _move_phandles(self, offset):
        self._change_phandles({node.phandle: node.phandle + offset for _, node in self.root.walk() if node.phandle})

    def _change_phandles(self, numbers):
        """In the nodes and in what refers to them"""
        for _, node in self.root.walk():
            for name in ("phandle", "linux,phandle"):
                if name in node.properties:
                    old = node.cells(name)[0]
                    node.set_cells(name, numbers.get(old, old))
        for node, name, at in self.references:
            if len(node.properties.get(name, b"")) >= at + 4:	# a parameter may have changed it
                old = struct.unpack_from(">I", node.properties[name], at)[0]
                patch(node, name, at, numbers.get(old, old))

    def _resolve(self, overlay):
        fixups = overlay.root.child("__fixups__")
        for label, places in fixups.properties.items() if fixups else ():
            path = self.symbol(label)
            target = self.node(path) if path else None
            if target is None:
                raise DevicetreeError(f"it needs {label}, which this Raspberry Pi does not have")
            if not target.phandle:
                target.set_cells("phandle", self.highest_phandle() + 1)
            for place in places.rstrip(b"\0").decode("ascii").split("\0"):
                node, name, at = place.rsplit(":", 2)
                patch(overlay.node(node), name, int(at), target.phandle)

    def _take_symbols(self, overlay, places):
        symbols = overlay.root.child("__symbols__")
        for label in symbols.properties if symbols else ():
            parts = symbols.text(label).split("/", 3)
            if len(parts) >= 3 and parts[2] == "__overlay__" and parts[1] in places:
                path = places[parts[1]].rstrip("/") + ("/" + parts[3] if len(parts) == 4 else "")
                self.root.make_child("__symbols__").set_text(label, path)

    # Parameters

    def has_parameter(self, name):
        overrides = self.root.child("__overrides__")
        return overrides is not None and name in overrides.properties

    def set_parameter(self, name, value):
        if not self.has_parameter(name):
            raise DevicetreeError(f"there is no parameter {name}")
        data = self.root.child("__overrides__").properties[name]
        at = 0
        while at + 4 <= len(data):
            phandle = struct.unpack_from(">I", data, at)[0]
            end = data.index(b"\0", at + 4)
            rule = data[at + 4:end].decode("latin-1")
            at = end + 1
            chosen = value
            if rule.endswith("="):			# the value is a cell, such as a phandle
                chosen, rule = str(struct.unpack_from(">I", data, at)[0]), rule[:-1]
                at += 4
            if phandle:
                node = self.by_phandle(phandle)[1]
                if node is not None:
                    set_by_rule(node, rule, chosen)
            else:
                self._choose_fragments(rule, is_true(value))

    def _choose_fragments(self, rule, value):
        """+ with a true value, - with a false one, = and ! as the value says and the other way"""
        for sign, number in re.findall(r"([-+=!])(\d+)", rule):
            for fragment in self.root.children:
                if fragment.name not in (f"fragment@{number}", f"fragment-{number}"):
                    continue
                if sign == "+" and value or sign == "=" and value or sign == "!" and not value:
                    rename(fragment, "__dormant__", "__overlay__")
                elif sign == "-" and value or sign == "=" and not value or sign == "!" and value:
                    rename(fragment, "__overlay__", "__dormant__")


def rename(node, old, new):
    child = node.child(old)
    if child is not None:
        child.name = new


def merge(target, source):
    for name, value in source.properties.items():
        if name == "bootargs" and value.strip(b"\0") and target.properties.get(name, b"").strip(b"\0"):
            value = target.properties[name].rstrip(b"\0") + b" " + value	# only this one is added to
        target.properties[name] = value
    for child in source.children:
        merge(target.make_child(child.name), child)


def patch(node, name, at, value):
    data = bytearray(node.properties[name])
    struct.pack_into(">I", data, at, value)
    node.properties[name] = bytes(data)


def is_true(text):
    word = text.strip().lower()
    if word in FALSE_WORDS:
        return False
    if word in TRUE_WORDS:
        return True
    try:
        return int(word, 0) != 0
    except ValueError:
        raise DevicetreeError(f"{text} is neither yes nor no") from None


def look_up(table, value):
    """{key=value,'key with signs'=value,other}: the last one without a key is for all others."""
    for item in re.findall(r"((?:'[^']*'|[^,'])+)", table):
        key, found, result = re.fullmatch(r"('[^']*'|[^=']*)(=?)(.*)", item, re.S).groups()
        if not found:
            return key.strip("'")
        if key.strip("'") == value:
            return result.strip("'")
    raise DevicetreeError(f"{value} is not one of its values")


def set_by_rule(node, rule, value):
    """One target of a parameter: the property, how it is written, and perhaps a fixed value or a table"""
    match = re.fullmatch(r"([^:;.#?!=\[{]+)([:;.#]|\?|!|\[)?(\d*)(=.*|\{.*\})?", rule, re.S)
    if match is None:
        # a name with a dot or another sign in it: the last sign before a number counts
        match = re.fullmatch(r"(.+?)([:;.#])(\d+)(=.*|\{.*\})?", rule, re.S)
    if match is None:
        raise DevicetreeError(f"its rule {rule} is not known")
    name, kind, at, extra = match.groups()
    if extra:
        value = extra[1:] if extra[0] == "=" else look_up(extra[1:-1], value)
    if kind in ("?", "!"):
        if is_true(value) != (kind == "!"):
            node.properties[name] = b""
        else:
            node.properties.pop(name, None)
    elif kind == "[":
        node.properties[name] = bytes.fromhex(value)
    elif kind:
        set_number(node, name, kind, int(at or 0), value)
    elif name == "name":
        node.name = value
    elif name == "status" and value.lower() in FALSE_WORDS + TRUE_WORDS:
        node.set_text(name, "okay" if is_true(value) else "disabled")
    elif name == "bootargs" and node.text(name):
        node.set_text(name, node.text(name) + " " + value)
    else:
        node.set_text(name, value)


def set_number(node, name, kind, at, value):
    size = {":": 4, ";": 2, ".": 1, "#": 8}[kind]
    word = value.strip().lower()
    if word in TRUE_WORDS:
        number = 1
    elif word in PULLS:
        number = PULLS[word]
    elif word in ("n", "no", "false"):
        number = 0
    else:
        try:
            number = int(word, 0)
        except ValueError:
            raise DevicetreeError(f"{value} is not a number") from None
    if name == "reg" and at == 0 and "@" in node.name:		# the address is in the name, too, or only there
        node.name = f"{node.name.split('@')[0]}@{number:x}"
        if name not in node.properties:
            return
    data = bytearray(node.properties.get(name, b"").ljust(at + size, b"\0"))
    data[at:at + size] = (number % (1 << (8 * size))).to_bytes(size, "big")
    node.properties[name] = bytes(data)
