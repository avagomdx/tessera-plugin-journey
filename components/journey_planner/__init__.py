"""Journey planner: the ESPHome side. smart_display.register_plugin() reads the id, version, tile memory and the
screen's texts from the manifest and translations/ beside this folder (docs/FIRMWARE_API.md of tessera-plugins).
`route` is the text entity of plugin.yaml that keeps the route chosen on the screen, `recent` the one that keeps the
stops chosen last."""
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import smart_display, text
from esphome.const import CONF_ID

# The core component every Tessera screen has; the plugin API lives in it.
DEPENDENCIES = ["smart_display"]

CONF_ROUTE = "route"
CONF_RECENT = "recent"

journey_planner_ns = cg.esphome_ns.namespace("journey_planner")
JourneyPlanner = journey_planner_ns.class_("JourneyPlanner", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(JourneyPlanner),
        cv.Optional(CONF_ROUTE): cv.use_id(text.Text),
        cv.Optional(CONF_RECENT): cv.use_id(text.Text),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await smart_display.register_plugin(var, __file__)
    if CONF_ROUTE in config:
        cg.add(var.set_route(await cg.get_variable(config[CONF_ROUTE])))
    if CONF_RECENT in config:
        cg.add(var.set_recent(await cg.get_variable(config[CONF_RECENT])))
