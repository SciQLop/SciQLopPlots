"""Speasy's HAPI servers and datasets may come empty: Speasy asks the server for their content on first use.

The tree shows them as folders. Opening one emits ``load_requested``; whoever mounted the inventory loads it, then calls
``load_finished``."""
import uuid

import pytest
import shiboken6
from PySide6.QtCore import QCoreApplication, QModelIndex, Qt
from PySide6.QtTest import QAbstractItemModelTester
from PySide6.QtWidgets import QTreeView

from SciQLopPlots import ProductsModel, ProductsModelNodeType, ProductsTreeFilterModel, ProductsView, QueryParser

store = pytest.importorskip("speasy_inventory_store")

SERVER, DATASET = "HapiServerIndex", "HapiDatasetIndex"


def _flush(n=10):
    for _ in range(n):
        QCoreApplication.processEvents()


class Hapi:
    """A HAPI provider with one empty server, ``knmi``, that ``load`` fills as Speasy does."""

    def __init__(self, inventory, kind=SERVER):
        self.inventory = inventory
        self.store = store.NativeStore()
        root = self.store.add(None, "", "hapi", "SpeasyIndex", "hapi", "hapi", None)
        self.server_row = self.store.add(root, "knmi", "knmi", kind, "hapi", "knmi",
                                         {"hapi_loaded": False, "x_url": "https://x"})
        self.store.finish()
        self.segment = inventory.attach("hapi", self.store)
        self.dataset = None

    def load_server(self, datasets=("ds",)):
        filling = store.NativeStore()
        filling.add(None, "", "knmi", SERVER, "hapi", "knmi", {"hapi_loaded": True})
        for name in datasets:
            self.dataset = filling.add(0, name, name, DATASET, "hapi", f"knmi/{name}",
                                       {"hapi_loaded": False, "title": "Solar wind"})
        filling.finish()
        segment = self.inventory.fill(self.segment << 32 | self.server_row, filling)
        self.dataset = None if self.dataset is None else segment << 32 | self.dataset

    def load_dataset(self, parameters=("speed",)):
        filling = store.NativeStore()
        filling.add(None, "", "ds", DATASET, "hapi", "knmi/ds", {"hapi_loaded": True})
        for name in parameters:
            filling.add(0, name, name, "ParameterIndex", "hapi", f"knmi/ds/{name}", {"units": "km/s"})
        filling.finish()
        self.inventory.fill(self.dataset, filling)


@pytest.fixture
def mounted(qtbot):
    inventory, name = store.Inventory(), f"speasy_{uuid.uuid4().hex[:8]}"
    model = ProductsModel.instance()
    model.mount_inventory([name], inventory, {})
    yield inventory, [name]
    model.remove_node([name])
    _flush()


@pytest.fixture
def tester():
    """It loads whatever it finds: gone before the next test."""
    checker = QAbstractItemModelTester(ProductsModel.instance(), QAbstractItemModelTester.FailureReportingMode.Fatal)
    yield checker
    shiboken6.delete(checker)


@pytest.fixture
def requests():
    seen = []
    model = ProductsModel.instance()
    keep = lambda path, product_id: seen.append((path, product_id))  # noqa: E731
    model.load_requested.connect(keep)
    yield seen
    model.load_requested.disconnect(keep)


def _names(path):
    return [n.name() for n in ProductsModel.node(path).children_nodes()]


def _index(model, path):
    index = QModelIndex()
    for name in path:
        index = next(i for i in (model.index(r, 0, index) for r in range(model.rowCount(index)))
                     if i.data(Qt.UserRole) == name)
    return index


def test_an_empty_server_shows_as_a_folder_to_open(mounted, requests):
    inventory, path = mounted
    Hapi(inventory)
    _flush()
    assert _names([*path, "hapi"]) == ["knmi"]
    model = ProductsModel.instance()
    server = _index(model, [*path, "hapi", "knmi"])
    assert ProductsModel.node([*path, "hapi", "knmi"]).node_type() == ProductsModelNodeType.FOLDER
    assert model.rowCount(server) == 0
    assert model.hasChildren(server) and model.canFetchMore(server)
    assert not model.canFetchMore(_index(model, [*path, "hapi"])) and not model.canFetchMore(QModelIndex())
    _flush()
    assert requests == [], "looking at it loads nothing"


def test_a_server_the_proxy_filled_has_nothing_to_load(mounted):
    """Its metadata still says it isn't loaded: Speasy's proxy gives plain folders."""
    inventory, path = mounted
    a = store.NativeStore()
    root = a.add(None, "", "hapi", "SpeasyIndex", "hapi", "hapi", None)
    full = a.add(root, "full", "full", "SpeasyIndex", "hapi", "full", {"hapi_loaded": False})
    a.add(full, "speed", "speed", "ParameterIndex", "hapi", "full/speed", None)
    a.add(root, "empty", "empty", "SpeasyIndex", "hapi", "empty", {"hapi_loaded": False})
    a.finish()
    inventory.attach("hapi", a)
    _flush()
    assert _names([*path, "hapi"]) == ["full"]
    model = ProductsModel.instance()
    assert not model.canFetchMore(_index(model, [*path, "hapi", "full"]))


def test_a_server_then_a_dataset_load(mounted, requests, tester):
    inventory, path = mounted
    hapi = Hapi(inventory)
    _flush()
    model, server_path = ProductsModel.instance(), [*path, "hapi", "knmi"]
    server = _index(model, server_path)
    model.fetchMore(server)
    _flush()
    assert (server_path, "hapi/knmi") in requests
    assert server.data() == "knmi (loading…)" and server.data(Qt.UserRole) == "knmi"
    assert not model.canFetchMore(server), "asked once"

    hapi.load_server()
    model.load_finished(server_path)
    server = _index(model, server_path)
    assert server.data() == "knmi" and not model.canFetchMore(server)
    assert _names(server_path) == ["ds"]

    model.fetchMore(_index(model, [*server_path, "ds"]))
    _flush()
    assert ([*server_path, "ds"], "hapi/knmi/ds") in requests
    hapi.load_dataset()
    model.load_finished([*server_path, "ds"])
    node = ProductsModel.node([*server_path, "ds", "speed"])
    assert node.node_type() == ProductsModelNodeType.PARAMETER
    assert node.metadata("speasy_id") == "hapi/knmi/ds/speed"


def test_a_dataset_without_parameters_leaves_the_tree(mounted):
    """As any folder with no product. The answer comes for a node that is gone."""
    inventory, path = mounted
    hapi = Hapi(inventory)
    hapi.load_server(("ds", "other"))
    hapi.dataset -= 1  # "ds"
    _flush()
    model, server_path = ProductsModel.instance(), [*path, "hapi", "knmi"]
    model.fetchMore(_index(model, [*server_path, "ds"]))
    hapi.load_dataset(parameters=())
    _flush()
    model.load_finished([*server_path, "ds"])
    assert _names(server_path) == ["other"]


def _opened(view, path):
    tree = view.findChild(QTreeView)
    for depth in range(1, len(path) + 1):
        tree.expand(_index(tree.model(), path[:depth]))
        _flush()
    return tree


def test_opening_the_row_in_the_view_loads_it(mounted, requests, qtbot):
    inventory, path = mounted
    hapi = Hapi(inventory)
    _flush()
    view = ProductsView()
    qtbot.addWidget(view)
    view.show()
    server_path = [*path, "hapi", "knmi"]
    tree = _opened(view, server_path[:-1])
    assert requests == []
    _opened(view, server_path)
    assert requests == [(server_path, "hapi/knmi")]
    tree.doItemsLayout()
    _flush()
    assert len(requests) == 1, "laying the rows out again asks nothing more"
    hapi.load_server()
    ProductsModel.instance().load_finished(server_path, "")
    _flush()
    server = _index(tree.model(), server_path)
    assert tree.isExpanded(server) and tree.model().rowCount(server) == 1


def test_a_failed_load_closes_the_row_and_opening_it_again_retries(mounted, requests, qtbot):
    inventory, path = mounted
    Hapi(inventory)
    _flush()
    view = ProductsView()
    qtbot.addWidget(view)
    view.show()
    server_path = [*path, "hapi", "knmi"]
    tree = _opened(view, server_path)
    ProductsModel.instance().load_finished(server_path, "knmi is unreachable")
    _flush()
    server = _index(tree.model(), server_path)
    assert not tree.isExpanded(server) and tree.model().hasChildren(server)
    assert server.data() == "knmi" and "knmi is unreachable" in server.data(Qt.ToolTipRole)
    tree.doItemsLayout()
    _flush()
    assert len(requests) == 1
    tree.expand(server)
    _flush()
    assert len(requests) == 2
    assert "unreachable" not in _index(tree.model(), server_path).data(Qt.ToolTipRole)


def test_a_search_leaves_empty_servers_out_and_loads_nothing(mounted, requests):
    inventory, path = mounted
    Hapi(inventory)
    _flush()
    filtered = ProductsTreeFilterModel()
    filtered.setSourceModel(ProductsModel.instance())
    filtered.set_query(QueryParser.parse("knmi"))
    for _ in range(200):
        _flush()
        if not filtered.searching():
            break
    names = [filtered.index(r, 0).data(Qt.UserRole) for r in range(filtered.rowCount())]
    assert path[0] not in names and requests == []


def test_a_refresh_empties_a_loaded_server_again(mounted):
    inventory, path = mounted
    hapi = Hapi(inventory)
    hapi.load_server()
    _flush()
    server_path = [*path, "hapi", "knmi"]
    assert _names(server_path) == ["ds"]
    Hapi(inventory)
    _flush()
    model = ProductsModel.instance()
    assert _names(server_path) == [] and model.canFetchMore(_index(model, server_path))


def test_what_is_left_to_load_for_a_saved_path(mounted, requests):
    inventory, path = mounted
    hapi = Hapi(inventory)
    model, server_path = ProductsModel.instance(), [*path, "hapi", "knmi"]
    product = [*server_path, "ds", "speed"]
    assert model.unloaded_id(product) == model.unloaded_id(["root", *server_path]) == "hapi/knmi"
    hapi.load_server()
    assert model.unloaded_id(product) == "hapi/knmi/ds" and model.unloaded_id(server_path) == ""
    hapi.load_dataset()
    assert model.unloaded_id(product) == "" and ProductsModel.node(product) is not None
    assert model.unloaded_id([*server_path, "ds", "nope"]) == model.unloaded_id([*path, "cda", "x"]) == ""
    assert model.unloaded_id([]) == ""
    _flush()
    assert requests == []
