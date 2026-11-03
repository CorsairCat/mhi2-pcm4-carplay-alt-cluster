# MU1476 settings construction and storage inspection

Read-only offline analysis of the saved MU1476 firmware. No production binaries
or SD contents changed by this inspection.

## How the page is constructed

The Porsche CAR activator uses
`de/audi/tghu/car/hmi/porschehigh/CarScreenFactory`. Its
`createScreen(int,int)` calls `CarScreenBag3.carSettingsCar(factory,int)` for
the vehicle-settings screen. The generated builder constructs Elektrobit
widgets, renderers and a `ListMenu` named `listMenu`; it sets three elements
per page and adds widgets to the tree. Named groups include sport individual,
light/visibility, heating/climate and locking. Visibility/availability and
content are bound to HMI models and vehicle configuration.

The builder assigns events with `setEvent(int)`. For example, the
light/visibility label, group and button use event 600023. Widget event
dispatch goes through `fireSMEvent` to `HMIService.fireSMEvent`. The state
machine handles navigation/actions; the screen factory constructs the requested
screen. A new label or database record alone does not register navigation.

The candidate injection seam is immediately after the stock factory's unique
call to the vehicle-settings builder, before its return. A helper could locate
the list, add one styled row and supply a dedicated page with controls. The new
event/screen/model identifiers and navigation/history dispatch still need to be
implemented and validated. There is no implemented native settings page yet.

Evidence: `private/analysis/pcm4-settings-input-20261101/` files
`car-settings-entry.json`, `menu-injection-seam.json`, `widget-apis.json`,
`screen-factories.json`, `menu-views.json`.

## Numeric range: representation versus acceptance

`IStorageAccess.getInt(III)I` and `setInt(III)V` take Java signed 32-bit
namespace, key and integer value arguments: -2147483648 through 2147483647.
The request initializer stores namespace/key unchanged as integer fields.
The request registry indexes namespaces with `Integer` and keys with `Long`.
No namespace/key clipping, masking or explicit range test was found in these
inspected methods. The downstream DSI methods use `(IJI)V`: a 32-bit namespace,
64-bit key, and 32-bit value or timeout. This does not widen the key accepted
by the `IStorageAccess` interface we intend to use.

The native persistence binary contains these SQL definitions:

```sql
CREATE TABLE IF NOT EXISTS "main"."persistence-data"(
 partition, key, type, value,
 PRIMARY KEY(partition, key) ON CONFLICT REPLACE
)
CREATE TABLE IF NOT EXISTS "main"."persistence-partitions"(
 name UNIQUE ON CONFLICT REPLACE, id INTEGER PRIMARY KEY, version
)
```

These definitions have no numeric CHECK/range constraint. Native DSI logs
describe namespace as `%d` and key as `%lld`. The complete native request path
has not been disassembled, so a whitelist, routing restriction, reserved value
or conversion elsewhere has not been excluded. API representability is not
proof of end-to-end accepted range or an official namespace reservation.
Proposed namespace 20547 and keys 1295253505/1295253506 fit the Java interface.
Their actual acceptance and persistence across restart remain Stage6 test gates.
`Integer.MIN_VALUE` is our candidate's missing-value sentinel, not evidence that
the stock API reserves that number.

## Where the settings live

Stock `RecoverPersistence.sh` copies an SD backup into
`/var/fw/persistence.sqlite`. `Persistence_Delete.sh` backs up that same file,
and `endsession.sh` exports it. These establish the stock database path; they
do not establish the backing mount/device or contents on the user's actual PCM.

Saved app image inspection identified/extracted:

- `eso/bin/apps/persistenceTNG_mibhigh`: native service, DSI handlers, SQLite
  backend and table definitions.
- `eso/lib/factories/libdsipersistenceproxy.so`: DSI proxy.
- `eso/bundles/arc.persistence_1.1.22.E20200602-0733.jar`: additional Java
  persistence service bundle; do not assume all clients use our HMI path.

Extraction inventory and native strings are under
`private/analysis/pcm4-settings-storage-20261102/`. Firmware extraction uses
the existing read-only QNX6 reader and validates both superblock checksums.

Page construction and events reside in Java classes in `lsd.jxe`; saved
preference values reside in the persistence service. The candidate's RAM
snapshot is only a bridge to the native CarPlay hook, not the persistent store.
